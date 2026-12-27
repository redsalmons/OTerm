cmake_minimum_required(VERSION 3.16)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" OTERM_VERSION LIMIT_COUNT 1)
project(OceanTerm VERSION "${OTERM_VERSION}" LANGUAGES C CXX)

if(APPLE)
    enable_language(OBJCXX)
    if(NOT CMAKE_OSX_DEPLOYMENT_TARGET)
        set(CMAKE_OSX_DEPLOYMENT_TARGET 12.0)
    endif()

    # Prefer project-local vcpkg dependencies when present: they are built
    # from source with the deployment target above, while Homebrew bottles
    # currently require macOS 26 and would break the macOS 11+ floor.
    if(CMAKE_OSX_ARCHITECTURES MATCHES "x86_64")
        set(_oterm_vcpkg_triplet "x64-osx")
    else()
        set(_oterm_vcpkg_triplet "arm64-osx")
    endif()
    set(_oterm_vcpkg_dir "${CMAKE_CURRENT_SOURCE_DIR}/vcpkg_installed/${_oterm_vcpkg_triplet}")
    if(EXISTS "${_oterm_vcpkg_dir}/lib")
        list(PREPEND CMAKE_PREFIX_PATH "${_oterm_vcpkg_dir}")
        set(ENV{PKG_CONFIG_PATH} "${_oterm_vcpkg_dir}/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
        if(EXISTS "${_oterm_vcpkg_dir}/tools/wxwidgets/wx-config")
            set(WX_CONFIG_EXECUTABLE "${_oterm_vcpkg_dir}/tools/wxwidgets/wx-config" CACHE FILEPATH "wx-config path" FORCE)
        endif()
    endif()
endif()

# Set C++ standard
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Build type
if(NOT CMAKE_BUILD_TYPE)
    if(WIN32)
        set(CMAKE_BUILD_TYPE RelWithDebInfo)
    else()
        set(CMAKE_BUILD_TYPE Debug)
    endif()
endif()

# Set output directories
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

find_package(OpenGL REQUIRED)
find_package(OpenSSL REQUIRED)

set(SOURCES
    src/AppWindow.cpp
    src/CustomTitleBar.cpp
    src/ConnectInfo.cpp
    src/ConnectionDialog.cpp
    src/DeviceConfig.cpp
    src/DeviceListPanel.cpp
    src/AddDeviceDialog.cpp
    src/SSHManager.cpp
    src/VTermManager.cpp
    src/TermGLCanvas.cpp
    src/FontAtlas.cpp
    src/FileTransferDialog.cpp
    src/AsynchronousSFTPTask.cpp
    src/GlobalConfig.cpp
    src/License.cpp
    src/AccountPanel.cpp
    src/UpgradeView.cpp
    src/AccountHttp.cpp
    src/SystemProxyDetector.cpp
    src/TranslationHelper.cpp
    src/CryptoUtils.cpp
    src/sync/SyncHttpClient.cpp
    src/sync/SyncCloud.cpp
    src/sync/SyncManifest.cpp
    src/sync/SyncState.cpp
    src/sync/SyncMembers.cpp
    src/sync/SyncEngine.cpp
    src/SettingsDialog.cpp
    src/MonospaceFontDialog.cpp
    src/TerminalTheme.cpp
    src/LocalTerminalManager.cpp
    src/TerminalPanel.cpp
    src/InfiniteSplitter.cpp
    src/LocalTerminalContainer.cpp
    src/SSHTerminalContainer.cpp
    src/EventProxy.cpp
    src/SplitTree.cpp
    src/SplitManager.cpp
    src/SplitContainer.cpp
    src/SplitterPanel.cpp
    src/RootPanel.cpp
    src/CommandInterceptor.cpp
    src/UserManualDialog.cpp
    src/UrlScheme.cpp
)

# Static vcpkg build for the universal Linux package: wx/libuv/libssh2/
# libvterm/curl/openssl link statically from vcpkg_installed/<triplet>
# (point CMAKE_PREFIX_PATH at it) while the desktop stack — GTK3, freetype,
# fontconfig, GL — stays dynamic since GTK loads its modules via dlopen.
option(OTERM_STATIC_LINUX "Link vcpkg deps statically for the universal Linux package" OFF)

if(WIN32)
    # ---- Windows: dependencies provided by vcpkg ----
    find_package(nlohmann_json CONFIG REQUIRED)
    find_package(libuv CONFIG REQUIRED)
    find_package(Libssh2 CONFIG REQUIRED)
    find_package(wxWidgets CONFIG REQUIRED COMPONENTS core base gl net html)

    add_executable(OceanTerm WIN32 ${SOURCES} src/font/DirectWriteRenderer.cpp)

    target_include_directories(OceanTerm PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/libvterm/include
    )

    # libvterm static library built per-arch (build_installer.ps1 builds it into libvterm/build-<arch>)
    if(CMAKE_GENERATOR_PLATFORM)
        string(TOLOWER "${CMAKE_GENERATOR_PLATFORM}" OTERM_ARCH)
    else()
        set(OTERM_ARCH "arm64")
    endif()
    set(VTERM_LIB ${CMAKE_CURRENT_SOURCE_DIR}/libvterm/build-${OTERM_ARCH}/Release/vterm.lib)

    if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
        target_compile_options(OceanTerm PRIVATE /utf-8 /DHAVE_LIBVTERM)
        target_compile_definitions(OceanTerm PRIVATE UNICODE _UNICODE WXUSINGDLL)
        target_link_options(OceanTerm PRIVATE /SUBSYSTEM:WINDOWS)
    elseif(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(OceanTerm PRIVATE -Wall -Wextra -DHAVE_LIBVTERM -g)
        target_compile_definitions(OceanTerm PRIVATE UNICODE _UNICODE WXUSINGDLL)
    endif()

    target_link_libraries(OceanTerm PRIVATE
        nlohmann_json::nlohmann_json
        $<IF:$<TARGET_EXISTS:libuv::uv_a>,libuv::uv_a,libuv::uv>
        libssh2::libssh2
        ${VTERM_LIB}
        dwrite
        ws2_32
        crypt32
        comctl32
        rpcrt4
        wx::core
        wx::base
        wx::gl
        wx::net
        wx::html
        OpenGL::GL
        OpenSSL::Crypto
        OpenSSL::SSL
    )
else()
    # ---- macOS / Unix: wx-config + pkg-config ----
    find_package(PkgConfig REQUIRED)
    find_package(nlohmann_json QUIET CONFIG)

    if(OTERM_STATIC_LINUX)
        # Same CONFIG targets as the Windows branch, resolving to the
        # static libraries vcpkg installed for this triplet.
        find_package(wxWidgets CONFIG REQUIRED COMPONENTS core base gl net html)
        find_package(libuv CONFIG REQUIRED)
        find_package(Libssh2 CONFIG REQUIRED)
    else()
        pkg_check_modules(VTERM REQUIRED IMPORTED_TARGET vterm)
        pkg_check_modules(LIBUV REQUIRED IMPORTED_TARGET libuv)
        pkg_check_modules(LIBSSH2 REQUIRED IMPORTED_TARGET libssh2)

        find_program(WX_CONFIG_EXECUTABLE wx-config REQUIRED)
        execute_process(
            COMMAND ${WX_CONFIG_EXECUTABLE} --cxxflags
            OUTPUT_VARIABLE WX_CXXFLAGS
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        execute_process(
            COMMAND ${WX_CONFIG_EXECUTABLE} --libs core,base,gl,net,adv,html
            OUTPUT_VARIABLE WX_LIBS
            OUTPUT_STRIP_TRAILING_WHITESPACE
        )
        # vcpkg's wx-config emits SDK framework paths (e.g. .../OpenGL.framework)
        # which ld64 rejects; rewrite them to -framework <name>.
        if(APPLE)
            string(REGEX REPLACE "(/[^ ]*)/([^/ ]+)\\.framework" "-framework \\2" WX_LIBS "${WX_LIBS}")
        endif()
        separate_arguments(WX_CXXFLAGS_LIST NATIVE_COMMAND "${WX_CXXFLAGS}")
    endif()

    if(APPLE)
        list(APPEND SOURCES
            src/font/CoreTextRenderer.mm
            src/MacTitleBar.mm
            src/MacKeyMonitor.mm
            src/MacIMEProxy.mm
            src/MacFolderAccess.mm
            src/AppleSignIn.mm
        )
    else()
        find_package(Freetype REQUIRED)
        find_package(Fontconfig REQUIRED)
        pkg_check_modules(GTK3 REQUIRED IMPORTED_TARGET gtk+-3.0)
        list(APPEND SOURCES src/font/FreeTypeRenderer.cpp)
    endif()

    add_executable(OceanTerm ${SOURCES})

    if(APPLE)
        set_source_files_properties(src/AppleSignIn.mm src/MacFolderAccess.mm src/font/CoreTextRenderer.mm PROPERTIES COMPILE_FLAGS "-fobjc-arc")
        set_source_files_properties(src/MacTitleBar.mm src/MacKeyMonitor.mm src/MacIMEProxy.mm PROPERTIES COMPILE_FLAGS "-x objective-c++")
    endif()

    target_include_directories(OceanTerm PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        $<$<BOOL:${OTERM_STATIC_LINUX}>:${CMAKE_CURRENT_SOURCE_DIR}/third_party/libvterm/include>
    )

    target_compile_options(OceanTerm PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:-Wall>
        $<$<COMPILE_LANGUAGE:CXX>:-Wextra>
        ${WX_CXXFLAGS_LIST}
    )

    if(OTERM_STATIC_LINUX)
        target_link_libraries(OceanTerm PRIVATE
            wx::core
            wx::base
            wx::gl
            wx::net
            wx::html
            $<IF:$<TARGET_EXISTS:libuv::uv_a>,libuv::uv_a,libuv::uv>
            libssh2::libssh2
            ${CMAKE_CURRENT_SOURCE_DIR}/third_party/libvterm/build-linux/libvterm.a
        )
        if(TARGET wx::adv)
            target_link_libraries(OceanTerm PRIVATE wx::adv)
        endif()
    else()
        target_link_libraries(OceanTerm PRIVATE
            PkgConfig::VTERM
            PkgConfig::LIBUV
            PkgConfig::LIBSSH2
        )
    endif()
    target_link_libraries(OceanTerm PRIVATE
        OpenGL::GL
        OpenSSL::Crypto
        OpenSSL::SSL
    )

    if(APPLE)
        target_link_libraries(OceanTerm PRIVATE "-lutil" "-lcurl")
        target_link_options(OceanTerm PRIVATE
            "SHELL:${WX_LIBS}"
            "LINKER:-framework,Foundation"
            "LINKER:-framework,Cocoa"
            "LINKER:-framework,Carbon"
            "LINKER:-framework,IOKit"
            "LINKER:-framework,CoreFoundation"
            "LINKER:-framework,CoreText"
            "LINKER:-framework,CoreGraphics"
            "LINKER:-framework,AppKit"
            "LINKER:-framework,Security"
            "LINKER:-framework,AuthenticationServices"
            "LINKER:-framework,SystemConfiguration"
        )
        # Re-sign with a stable identity so Keychain ACLs survive rebuilds;
        # ad-hoc signatures change every build and re-prompt for the vault.
        add_custom_command(TARGET OceanTerm POST_BUILD
            COMMAND ${CMAKE_COMMAND}
                -DOTERM_BIN=$<TARGET_FILE:OceanTerm>
                -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/SignMacOS.cmake
            COMMENT "Re-signing OceanTerm for stable Keychain ACL"
            VERBATIM
        )
    elseif(UNIX)
        separate_arguments(WX_LIBS_LIST NATIVE_COMMAND "${WX_LIBS}")
        target_link_libraries(OceanTerm PRIVATE ${WX_LIBS_LIST} pthread Freetype::Freetype
            Fontconfig::Fontconfig PkgConfig::GTK3)
    endif()

    if(nlohmann_json_FOUND)
        target_link_libraries(OceanTerm PRIVATE nlohmann_json::nlohmann_json)
    else()
        find_path(NLOHMANN_JSON_INCLUDE_DIR nlohmann/json.hpp
            PATHS
                /opt/homebrew/include
                /usr/local/include
        )
        if(NOT NLOHMANN_JSON_INCLUDE_DIR)
            message(FATAL_ERROR "nlohmann/json.hpp not found. Install it with: brew install nlohmann-json")
        endif()
        target_include_directories(OceanTerm PRIVATE ${NLOHMANN_JSON_INCLUDE_DIR})
    endif()
endif()

# Copy resources if they exist
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/src/resources)
    add_custom_command(TARGET OceanTerm POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/src/resources
        $<TARGET_FILE_DIR:OceanTerm>/resources
    )
endif()

# Copy config directory
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/config)
    add_custom_command(TARGET OceanTerm POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/config
        $<TARGET_FILE_DIR:OceanTerm>/config
    )
endif()

if(WIN32 OR OTERM_STATIC_LINUX)
    find_package(CURL CONFIG REQUIRED)
    target_link_libraries(OceanTerm PRIVATE CURL::libcurl)
elseif(NOT APPLE)
    pkg_check_modules(ACCOUNT_CURL REQUIRED IMPORTED_TARGET libcurl)
    target_link_libraries(OceanTerm PRIVATE PkgConfig::ACCOUNT_CURL)
endif()

# Defaults point at the official account service so out-of-the-box builds
# (Windows/Linux/macOS) carry sign-in and Pro purchase. Self-hosters override
# both with -DOTERM_ACCOUNT_ORIGIN/-DOTERM_GITHUB_CLIENT_ID at configure time.
set(OTERM_ACCOUNT_ORIGIN "https://oterm-home.freedomsalmon.com" CACHE STRING "Trusted HTTPS origin of the OTerm account Worker")
set(OTERM_GITHUB_CLIENT_ID "Ov23lihOLQT4PuevZZyh" CACHE STRING "Public client ID of the GitHub device flow app")
if(OTERM_GITHUB_CLIENT_ID)
    if(NOT OTERM_GITHUB_CLIENT_ID MATCHES "^[A-Za-z0-9._-]+$")
        message(FATAL_ERROR "Invalid GitHub client ID")
    endif()
    target_compile_definitions(OceanTerm PRIVATE OTERM_GITHUB_CLIENT_ID="${OTERM_GITHUB_CLIENT_ID}")
endif()
if(OTERM_ACCOUNT_ORIGIN)
    if(NOT OTERM_ACCOUNT_ORIGIN MATCHES "^https://[A-Za-z0-9.-]+(:[0-9]+)?$")
        message(FATAL_ERROR "OTERM_ACCOUNT_ORIGIN must be an HTTPS origin without a path")
    endif()
    target_compile_definitions(OceanTerm PRIVATE OTERM_ACCOUNT_ORIGIN="${OTERM_ACCOUNT_ORIGIN}")
endif()

# StoreKit 2 (IAP) is Swift-only; only Ninja/Xcode generators can mix it in.
# Other generators simply build without the purchase button.
# Migrate existing build directories off the retired consumable SKU.
if(OTERM_APPLE_PRODUCT_ID STREQUAL "com.oceanterm.pro")
    unset(OTERM_APPLE_PRODUCT_ID CACHE)
endif()
set(OTERM_APPLE_PRODUCT_ID "com.oceanterm.pro.lifetime" CACHE STRING "App Store non-consumable product ID")
if(APPLE AND CMAKE_GENERATOR MATCHES "Ninja|Xcode")
    # swiftc takes -target, not -arch; map the requested macOS arch onto it.
    if(CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
        set(CMAKE_Swift_COMPILER_TARGET "x86_64-apple-macosx${CMAKE_OSX_DEPLOYMENT_TARGET}")
    else()
        set(CMAKE_Swift_COMPILER_TARGET "arm64-apple-macosx${CMAKE_OSX_DEPLOYMENT_TARGET}")
    endif()
    enable_language(Swift)
    # Compile the Swift source into the app target itself: as a static
    # archive its type metadata is not fully registered, and generic
    # instantiations at runtime crash in swift_getTypeByMangledName.
    # -parse-as-library keeps swiftc from emitting a second main.
    target_compile_options(OceanTerm PRIVATE
        $<$<COMPILE_LANGUAGE:Swift>:-parse-as-library>)
    target_sources(OceanTerm PRIVATE src/IapPurchase.cpp src/StoreKitIAP.swift)
    target_compile_definitions(OceanTerm PRIVATE
        OTERM_APPLE_IAP=1 OTERM_APPLE_PRODUCT_ID="${OTERM_APPLE_PRODUCT_ID}")
endif()

# Copy locales directory
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/locales)
    add_custom_command(TARGET OceanTerm POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/locales
        $<TARGET_FILE_DIR:OceanTerm>/locales
    )
endif()

# Copy user manual (HTML + images) next to the executable / into app bundles
if(EXISTS ${CMAKE_CURRENT_SOURCE_DIR}/docs/manual)
    add_custom_command(TARGET OceanTerm POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/docs/manual
        $<TARGET_FILE_DIR:OceanTerm>/manual
    )
endif()
