// Runs the production asynchronous transfer queue against the loopback fixture.
#include "AsynchronousSFTPTask.h"
#include <wx/stdpaths.h>
#include <wx/filename.h>
#include <fstream>
#include <iostream>
#include <filesystem>

void SSHLogWrite(const std::string&) {}
void SSHLogWriteErr(const std::string& message) { std::cerr << message << '\n'; }

class SFTPProbe : public wxApp {
    DeviceConfig device;
    std::filesystem::path directory;
    std::string payload;
    wxTimer watchdog;
    int result = 1;

    void Finish(bool success) {
        watchdog.Stop();
        result = success ? 0 : 1;
        CallAfter([this] { ExitMainLoop(); });
    }
    void Queue(const char* action) {
        FileTransferTask task{};
        task.id = action;
        task.device_id = device.id;
        task.local = (directory / (std::string(action) + "-中文.txt")).string();
        task.remote = "/roundtrip.txt";
        task.action = action;
        task.size = payload.size();
        AsynchronousSFTPTask::QueueTransferTask(this, device, task);
    }
public:
    bool OnInit() override {
        SetAppName("OceanTermSFTPProbe");
        SetExitOnFrameDelete(false);
        const char* port = std::getenv("OTERM_TEST_PORT");
        const char* password = std::getenv("OTERM_TEST_PASSWORD");
        if (!port || !password) return false;
        device.id = "loopback-fixture";
        device.address = "127.0.0.1";
        device.port = port;
        device.username = "test";
        device.password = password;
        device.auth_method = "password";
        directory = std::filesystem::path(wxStandardPaths::Get().GetUserLocalDataDir().ToStdString(wxConvUTF8))
            / ("transfer-" + std::to_string(wxGetProcessId()));
        std::filesystem::create_directories(directory);
        for (int i = 0; i < 512; ++i) payload += "OceanTerm: 中文 / 日本語 / Français\n";
        std::ofstream(directory / "upload-中文.txt", std::ios::binary) << payload;
        Bind(wxEVT_FILE_TRANSFER_COMPLETE, [this](wxCommandEvent& event) {
            auto data = nlohmann::json::parse(event.GetString().ToStdString(wxConvUTF8));
            if (data["status"] != "completed") {
                std::cerr << "Transfer failed: " << data["result"] << '\n';
                Finish(false);
            } else if (data["action"] == "upload") {
                CallAfter([this] { Queue("download"); });
            } else {
                std::ifstream file(directory / "download-中文.txt", std::ios::binary);
                std::string downloaded((std::istreambuf_iterator<char>(file)), {});
                const bool equal = downloaded == payload;
                std::cout << "SFTP upload/download byte comparison: " << (equal ? "PASS" : "FAIL")
                          << " (" << downloaded.size() << " bytes)\n";
                Finish(equal);
            }
        });
        watchdog.SetOwner(this);
        Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
            std::cerr << "SFTP test timed out\n";
            Finish(false);
        }, watchdog.GetId());
        watchdog.StartOnce(45000);
        CallAfter([this] { Queue("upload"); });
        return true;
    }
    int OnRun() override {
        wxApp::OnRun();
        return result;
    }
    int OnExit() override {
        AsynchronousSFTPTask::CleanAllActiveTasks();
        if (!directory.empty()) std::filesystem::remove_all(directory);
        return wxApp::OnExit();
    }
};

wxIMPLEMENT_APP(SFTPProbe);
