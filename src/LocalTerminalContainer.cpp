#include "LocalTerminalContainer.h"
#include "SSHManager.h"
#include "TerminalTheme.h"
#include "TranslationHelper.h"
#ifdef __APPLE__
#include "MacFolderAccess.h"
#endif
#include <fstream>
#include <filesystem>
#include <iostream>
#include <cstring>

#define CONTAINER_LOG(msg) ((void)0)

namespace {

// Lines shells print when job control cannot be initialized under the App
// Sandbox (tty ioctls such as TIOCSPGRP are denied).
const char* kNoiseSubstrings[] = {
    "can't set tty pgrp",
    "cannot set terminal process group",
    "no job control in this shell",
    // Apple's bash prints this nag whenever the account shell is zsh,
    // even for non-login shells; it cannot be disabled.
    "The default interactive shell is now zsh",
    "To update your account to use zsh",
    "For more details, please visit https://support.apple.com/kb/HT208050",
};

bool IsSandboxNoiseLine(const std::string& line) {
    for (const char* s : kNoiseSubstrings) {
        if (line.find(s) != std::string::npos) return true;
    }
    return false;
}

// Decide whether an incomplete trailing line could still grow into a noise
// line: it may be a prefix of a noise substring, end with a partial noise
// substring, or start with a shell prompt prefix like "zsh: ".
bool CouldBecomeNoiseLine(const std::string& tail) {
    if (tail.empty()) return false;
    static const char* kShellPrefixes[] = {"zsh:", "bash:", "sh:", "dash:", "ksh:", "fish:"};
    for (const char* p : kShellPrefixes) {
        size_t n = std::strlen(p);
        if (tail.size() <= n && std::strncmp(tail.data(), p, tail.size()) == 0) return true;
    }
    for (const char* s : kNoiseSubstrings) {
        size_t slen = std::strlen(s);
        size_t maxCheck = std::min(tail.size(), slen - 1);
        for (size_t k = 1; k <= maxCheck; ++k) {
            if (std::memcmp(tail.data() + tail.size() - k, s, k) == 0) return true;
        }
    }
    return false;
}

} // namespace

LocalTerminalContainer::LocalTerminalContainer(int rows, int cols, const std::string& shell)
    : m_terminalManager(),
      m_vtermManager(),
      m_event_proxy(std::make_shared<EventProxy>()),
      m_frontBuffer(),
      m_backBuffer(),
      m_rows(rows),
      m_cols(cols),
      m_hasDamage(false) {
    
    CONTAINER_LOG("LocalTerminalContainer constructor rows=" << rows << " cols=" << cols << " shell=" << shell);
    
    m_frontBuffer.resize(rows, cols);
    m_backBuffer.resize(rows, cols);

    m_vtermManager.initialize(rows, cols);
    m_vtermManager.set_damage_callback([this](VTermRect rect, const std::vector<std::vector<VTermManager::TerminalCell>>& cells) {
        m_hasDamage = true;
    });

    if (!m_terminalManager.Start(shell)) {
        std::cerr << "LocalTerminalContainer: Failed to start LocalTerminalManager" << std::endl;
    }

#ifdef __APPLE__
    m_sandboxed = MacFolderAccess::IsSandboxed();
    // Sandboxed (App Store) builds cannot read the user's shell config
    // (~/.zshrc etc.) because child processes inherit the sandbox. Print a
    // notice into the terminal itself instead of a modal dialog.
    if (m_sandboxed) {
        const std::string notice = TranslationHelper::Tr("sandboxLocalTerminalNotice").ToStdString();
        const std::string line = "\r\n" + notice + "\r\n";
        m_vtermManager.write_input(line.data(), static_cast<int>(line.size()));
        m_vtermManager.flush_damage();
        UpdateBackBuffer();
        TriggerDamage();
    }
#endif

#ifdef _WIN32
    // Timer setup
    m_readTimer.SetOwner(this, READ_TIMER_ID);
    Bind(wxEVT_TIMER, &LocalTerminalContainer::OnReadTimer, this, READ_TIMER_ID);
    
    // Start reading with 15ms intervals (~60 FPS polling)
    m_readTimer.Start(15);
#elif defined(__APPLE__)
    // Register the PTY master fd directly on the main CFRunLoop.
    // wxEventLoop::GetActive() returns null during CallAfter dispatch on
    // wxOSX, so wxEventLoopSource registration was unreliable — the terminal
    // came up blank whenever no usable "active" loop existed.
    {
        CFSocketContext ctx;
        memset(&ctx, 0, sizeof(ctx));
        ctx.info = this;
        m_cfSocket = CFSocketCreateWithNative(kCFAllocatorDefault,
                                              m_terminalManager.GetFd(),
                                              kCFSocketReadCallBack,
                                              &LocalTerminalContainer::OnFdReady,
                                              &ctx);
        if (m_cfSocket) {
            CFRunLoopSourceRef src = CFSocketCreateRunLoopSource(kCFAllocatorDefault, m_cfSocket, 0);
            CFRunLoopAddSource(CFRunLoopGetMain(), src, kCFRunLoopCommonModes);
            CFRelease(src);
        }
        SSH_LOG("LocalTerminalContainer: CFSocket registered, fd=" << m_terminalManager.GetFd()
                << " socket=" << (void*)m_cfSocket);
        ProcessRead(); // Drain anything already waiting on the fd
    }
#else
    // Linux/Unix: Register FD with the active event loop
    auto registerFd = [this]() {
        wxEventLoopBase* loop = wxEventLoop::GetActive();
        if (loop && m_terminalManager.GetFd() >= 0 && !m_fdSource) {
            m_fdSource = loop->AddSourceForFD(m_terminalManager.GetFd(), this, wxEVENT_SOURCE_INPUT);
            ProcessRead(); // Drain any data that arrived before registration
        }
    };

    if (wxEventLoop::GetActive()) {
        registerFd();
    } else if (wxTheApp) {
        wxTheApp->CallAfter(registerFd);
    }
#endif
    
    // Update initial screen display
    UpdateBackBuffer();
    TriggerDamage();
}

LocalTerminalContainer::~LocalTerminalContainer() {
    StopTerminal();
}

const ScreenBuffer* LocalTerminalContainer::GetFrontBuffer() const {
    return &m_frontBuffer;
}

void LocalTerminalContainer::CopyFrontBuffer(ScreenBuffer& dest) const {
    dest = m_frontBuffer;
}

void LocalTerminalContainer::SetUIHandler(wxWindow* ui_handler) {
    if (m_event_proxy) {
        m_event_proxy->SetTarget(ui_handler);
    }
}

void LocalTerminalContainer::ClearUIHandler() {
    if (m_event_proxy) {
        m_event_proxy->SetTarget(nullptr);
    }
}

void LocalTerminalContainer::StopTerminal() {
#ifdef _WIN32
    m_readTimer.Stop();
#elif defined(__APPLE__)
    if (m_cfSocket) {
        CFSocketInvalidate(m_cfSocket);
        CFRelease(m_cfSocket);
        m_cfSocket = nullptr;
    }
#else
    if (m_fdSource) {
        delete m_fdSource;
        m_fdSource = nullptr;
    }
#endif
    m_terminalManager.Stop();
}

void LocalTerminalContainer::QueueInput(const std::string& input) {
    if (input.empty()) return;
#ifdef __APPLE__
    if (m_sandboxed && input == "\x03") {
        // Under the sandbox the tty's foreground pgrp is never set, so \x03
        // produces no SIGINT. Signal the shell's process group directly.
        m_terminalManager.SendInterrupt();
    }
#endif
    m_terminalManager.Write(input.c_str(), input.length());
}

void LocalTerminalContainer::Resize(int rows, int cols) {
    if (rows <= 0 || cols <= 0) return;

    m_rows = rows;
    m_cols = cols;

    m_vtermManager.resize(rows, cols);
    m_terminalManager.Resize(rows, cols);

    m_frontBuffer.resize(rows, cols);
    m_frontBuffer.clear();
    m_backBuffer.resize(rows, cols);
    m_backBuffer.clear();

    UpdateBackBuffer();
    TriggerDamage();
}

void LocalTerminalContainer::Scroll(int lines) {
    if (lines > 0) {
        m_vtermManager.scroll_up(lines);
    } else {
        m_vtermManager.scroll_down(-lines);
    }
    UpdateBackBuffer();
    TriggerDamage();
}

void LocalTerminalContainer::ResetScrollToBottom() {
    m_vtermManager.set_scroll_offset(0);
    UpdateBackBuffer();
    TriggerDamage();
}

bool LocalTerminalContainer::IsSessionAlive() const {
    return m_terminalManager.IsRunning();
}

bool LocalTerminalContainer::IsInAlternateScreen() const {
    return m_vtermManager.is_in_alternate_screen();
}

int LocalTerminalContainer::GetScrollOffset() const {
    return m_vtermManager.get_scroll_offset();
}

std::string LocalTerminalContainer::GetCurrentLineText() const {
    int r = m_frontBuffer.cursor_row;
    if (r < 0 || r >= (int)m_frontBuffer.cells.size()) {
        return "";
    }
    const auto& row = m_frontBuffer.cells[r];
    wxString line;
    for (const auto& cell : row) {
        if (cell.char_code >= 32 && cell.char_code != 0xffffffff) {
            line += wxUniChar(cell.char_code);
        } else if (cell.width > 1 && cell.char_code == 0) {
            continue;
        } else {
            line += ' ';
        }
    }
    return line.ToStdString();
}

#if defined(__APPLE__)
void LocalTerminalContainer::OnFdReady(CFSocketRef, CFSocketCallBackType, CFDataRef, const void*, void* info) {
    static_cast<LocalTerminalContainer*>(info)->ProcessRead();
}
#endif

#ifndef _WIN32
void LocalTerminalContainer::OnReadWaiting() {
    ProcessRead();
}

void LocalTerminalContainer::OnWriteWaiting() {
    // Nothing to do for write
}

void LocalTerminalContainer::OnExceptionWaiting() {
    StopTerminal();
    TriggerDamage();
}
#endif

#ifdef _WIN32
void LocalTerminalContainer::OnReadTimer(wxTimerEvent& event) {
    if (!m_terminalManager.IsRunning()) {
        m_readTimer.Stop();
        return;
    }
    ProcessRead();
}
#endif

void LocalTerminalContainer::ProcessRead() {
    if (!m_terminalManager.IsRunning()) {
        return;
    }

    char buffer[8192];
    bool has_data = false;
    bool budget_exhausted = false;
    // Cap bytes processed per pass so heavy output yields the UI thread
    // between chunks and the canvas can repaint progressively.
    static constexpr size_t kMaxBytesPerPass = 256 * 1024;
    size_t budget = kMaxBytesPerPass;

    // Read loop (since it's non-blocking PeekNamedPipe)
    while (true) {
        int bytesRead = m_terminalManager.Read(buffer, sizeof(buffer));
        if (bytesRead > 0) {
            if (m_sandboxed) {
                FilterSandboxNoise(buffer, bytesRead);
            } else {
                m_vtermManager.write_input_no_flush(buffer, bytesRead);
            }
            has_data = true;
            if ((size_t)bytesRead >= budget) {
                budget_exhausted = true;
                break;
            }
            budget -= (size_t)bytesRead;
        } else if (bytesRead == -2) {
            // EAGAIN / No data available
            break;
        } else if (bytesRead == 0) {
            // EOF: shell has exited
            StopTerminal();
            TriggerDamage();
            return;
        } else {
            // Error
            StopTerminal();
            TriggerDamage();
            return;
        }
    }

    if (has_data) {
        m_vtermManager.flush_damage();
    }

    if (m_hasDamage) {
        UpdateBackBuffer();
        TriggerDamage();
        m_hasDamage = false;
    }

    // Continue draining on the next event loop iteration if the budget ran out.
    if (budget_exhausted) {
        CallAfter([this]() {
            if (m_terminalManager.IsRunning()) {
                ProcessRead();
            }
        });
    }
}

void LocalTerminalContainer::FilterSandboxNoise(const char* data, int len) {
    m_noisePending.append(data, len);

    std::string clean;
    size_t pos = 0;
    for (;;) {
        size_t nl = m_noisePending.find('\n', pos);
        if (nl == std::string::npos) break;
        const size_t lineStart = pos;
        pos = nl + 1;
        if (!IsSandboxNoiseLine(m_noisePending.substr(lineStart, pos - lineStart))) {
            clean.append(m_noisePending, lineStart, pos - lineStart);
        }
    }
    m_noisePending.erase(0, pos);

    // Flush the incomplete tail unless it could still grow into a noise
    // line; cap the hold so prompts without newlines are not delayed.
    if (!CouldBecomeNoiseLine(m_noisePending) || m_noisePending.size() > 512) {
        clean += m_noisePending;
        m_noisePending.clear();
    }

    if (!clean.empty()) {
        m_vtermManager.write_input_no_flush(clean.data(), static_cast<int>(clean.size()));
    }
}

void LocalTerminalContainer::UpdateBackBuffer() {
    int vterm_rows = m_vtermManager.get_rows();
    for (int row = 0; row < vterm_rows; ++row) {
        const auto& row_cells = m_vtermManager.get_screen_row(row);
        for (int col = 0; col < m_cols; ++col) {
            CellInstance& inst = m_backBuffer.cells[row][col];
            inst.cell_x = (float)col;
            inst.cell_y = (float)row;
            if (col < (int)row_cells.size()) {
                const auto& cell = row_cells[col];
                inst.fg_color = cell.fg_color;
                inst.bg_color = cell.bg_color;
                inst.char_code = cell.char_code;
                inst.width = cell.width;
                inst.attrs = cell.attrs;
            } else {
                // History rows are trimmed; missing cells render as blank.
                inst.fg_color = PackCellColorDefault(CELL_COLOR_DEFAULT_FG);
                inst.bg_color = PackCellColorDefault(CELL_COLOR_DEFAULT_BG);
                inst.char_code = 0;
                inst.width = 1;
                inst.attrs = 0;
            }
        }
    }

    VTermPos cursor_pos = m_vtermManager.get_cursor_pos();
    m_backBuffer.cursor_row = cursor_pos.row;
    m_backBuffer.cursor_col = cursor_pos.col;

    SwapBuffers();
}

void LocalTerminalContainer::SwapBuffers() {
    std::swap(m_frontBuffer, m_backBuffer);
}

void LocalTerminalContainer::TriggerDamage() {
    if (m_event_proxy) {
        VTermPos cursor = m_vtermManager.get_cursor_pos();
        m_event_proxy->PostDamageEvent(m_rows, m_cols, cursor.row, cursor.col, 0);
    }
}
