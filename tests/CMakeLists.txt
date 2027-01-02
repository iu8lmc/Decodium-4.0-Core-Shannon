# The sanitizers make the signal processing many times slower: more time for
# the tests of the current directory.
function (decodium_slow_down_tests_under_sanitizers)
  if (NOT CMAKE_CXX_FLAGS MATCHES "-fsanitize")
    return ()
  endif ()
  get_property (_tests DIRECTORY PROPERTY TESTS)
  foreach (_test IN LISTS _tests)
    get_property (_limit TEST ${_test} PROPERTY TIMEOUT)
    if (NOT _limit)
      set (_limit 300)   # the --timeout of the workflow
    endif ()
    math (EXPR _limit "${_limit} * 6")
    set_property (TEST ${_test} PROPERTY TIMEOUT ${_limit})
    set_property (TEST ${_test} APPEND PROPERTY ENVIRONMENT "DECODIUM_TEST_TIME_SCALE=12" "QTEST_FUNCTION_TIMEOUT=1800000")
  endforeach ()
endfunction ()

find_package (Qt6Test 5 REQUIRED)

if (TARGET Qt6::qmltestrunner)
  foreach (settings_qml_test IN ITEMS settings_search settings_sidebar radio_audio_diagnostics dxcalendar dxcluster_calendar tooltip_template)
    add_test (NAME test_qml_${settings_qml_test}
      COMMAND $<TARGET_FILE:Qt6::qmltestrunner>
        -input "${CMAKE_CURRENT_SOURCE_DIR}/qml/tst_${settings_qml_test}.qml")
    set_tests_properties (test_qml_${settings_qml_test} PROPERTIES
      ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software"
      TIMEOUT 30)
  endforeach ()
endif ()

add_executable (test_freedv_rade_live test_freedv_rade_live.cpp)
target_include_directories (test_freedv_rade_live PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_freedv_rade_live PRIVATE decodium_freedv Qt6::Test)
set_target_properties (test_freedv_rade_live PROPERTIES
  AUTOMOC ON CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_freedv_rade_live COMMAND $<TARGET_FILE:test_freedv_rade_live>)
set_tests_properties (test_freedv_rade_live PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90)

add_executable (test_dxcalendar_cache test_dxcalendar_cache.cpp
  ../src/services/DxCalendarCache.cpp ../src/services/DxCalendarCache.h)
target_include_directories (test_dxcalendar_cache PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_definitions (test_dxcalendar_cache PRIVATE DECODIUM_TEST_DIR="${CMAKE_BINARY_DIR}")
target_link_libraries (test_dxcalendar_cache PRIVATE Qt6::Core Qt6::Concurrent Qt6::Test)
set_target_properties (test_dxcalendar_cache PROPERTIES AUTOMOC ON CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_dxcalendar_cache COMMAND $<TARGET_FILE:test_dxcalendar_cache>)
set_tests_properties (test_dxcalendar_cache PROPERTIES TIMEOUT 30)

add_executable (test_dxcalendar_integration test_dxcalendar_integration.cpp
  ../src/services/DxCalendarCache.cpp ../src/services/DxCalendarCache.h)
target_include_directories (test_dxcalendar_integration PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_definitions (test_dxcalendar_integration PRIVATE
  DECODIUM_TEST_DIR="${CMAKE_BINARY_DIR}" DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_dxcalendar_integration PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Concurrent Qt6::Test)
set_target_properties (test_dxcalendar_integration PROPERTIES AUTOMOC ON CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_dxcalendar_integration COMMAND $<TARGET_FILE:test_dxcalendar_integration>)
set_tests_properties (test_dxcalendar_integration PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 30)

#
# Compiler options
#
set (CMAKE_CXX_STANDARD 11)
add_compile_options ("$<$<COMPILE_LANGUAGE:Fortran>:-Wall;-Wno-conversion;-fno-second-underscore;-fno-f2c>")
add_compile_options ("$<$<AND:$<COMPILE_LANGUAGE:Fortran>,$<CONFIG:Debug>>:-fbounds-check>")
add_compile_options ("$<$<AND:$<COMPILE_LANGUAGE:Fortran>,$<NOT:$<CONFIG:Debug>>>:-funroll-all-loops>")
add_compile_options ("$<$<AND:$<OR:$<COMPILE_LANGUAGE:C>,$<COMPILE_LANGUAGE:CXX>>,$<OR:$<C_COMPILER_ID:GNU>,$<C_COMPILER_ID:Clang>,$<C_COMPILER_ID:AppleClang>>>:-Wall;-Wextra>")
add_compile_options ("$<$<AND:$<COMPILE_LANGUAGE:CXX>,$<CXX_COMPILER_ID:GNU>>:-Wno-pragmas>")
add_compile_options ("$<$<AND:$<OR:$<C_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:GNU>>,$<NOT:$<CONFIG:Debug>>>:-fdata-sections;-ffunction-sections>")
if (${OPENMP_FOUND} OR APPLE)
  add_compile_options ("$<$<AND:$<OR:$<COMPILE_LANGUAGE:C>,$<COMPILE_LANGUAGE:CXX>>,$<C_COMPILER_ID:GNU>>:${OpenMP_C_FLAGS}>")
endif ()

# Tell CMake to run moc when necessary
set (CMAKE_AUTOMOC ON)

add_executable (test_cat_share_cw test_cat_share_cw.cpp
  ../src/radio/DecodiumCatShare.cpp ../src/radio/DecodiumCatShare.h)
target_include_directories (test_cat_share_cw PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_cat_share_cw PRIVATE decodium_cw Qt6::Test Qt6::Network)
set_target_properties (test_cat_share_cw PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_cat_share_cw COMMAND $<TARGET_FILE:test_cat_share_cw>)
set_tests_properties (test_cat_share_cw PROPERTIES TIMEOUT 60)

add_executable (cat_share_hamlib_client cat_share_hamlib_client.cpp)
target_link_libraries (cat_share_hamlib_client PRIVATE Hamlib::Hamlib)
set_target_properties (cat_share_hamlib_client PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_dependencies (test_cat_share_cw cat_share_hamlib_client)
target_compile_definitions (test_cat_share_cw PRIVATE
  HAMLIB_TEST_CLIENT="$<TARGET_FILE:cat_share_hamlib_client>")

# Optional two-repository interoperability test; no external checkout is
# downloaded and no physical radio/serial/audio device is accessed.
set (DECODIUM_DECOLOG_SOURCE_DIR "" CACHE PATH "DecoDXLog checkout for CAT CW interoperability tests")
if (EXISTS "${DECODIUM_DECOLOG_SOURCE_DIR}/src/core/RigControl.cpp")
  add_executable (test_cat_share_interop test_cat_share_interop.cpp
    ../src/radio/DecodiumCatShare.cpp ../src/radio/DecodiumCatShare.h
    ${DECODIUM_DECOLOG_SOURCE_DIR}/src/core/RigControl.cpp
    ${DECODIUM_DECOLOG_SOURCE_DIR}/src/core/RigControl.h
    ${DECODIUM_DECOLOG_SOURCE_DIR}/src/core/RigLink.h
    ${DECODIUM_DECOLOG_SOURCE_DIR}/src/core/CatShare.cpp
    ${DECODIUM_DECOLOG_SOURCE_DIR}/src/core/CatShare.h
    ${DECODIUM_DECOLOG_SOURCE_DIR}/src/core/CwKeyer.cpp
    ${DECODIUM_DECOLOG_SOURCE_DIR}/src/core/CwKeyer.h
    ${DECODIUM_DECOLOG_SOURCE_DIR}/src/core/SerialPorts.cpp)
  target_include_directories (test_cat_share_interop PRIVATE ${CMAKE_SOURCE_DIR}
    ${DECODIUM_DECOLOG_SOURCE_DIR}/src)
  target_link_libraries (test_cat_share_interop PRIVATE decodium_cw Qt6::Test Qt6::Network)
  target_compile_definitions (test_cat_share_interop PRIVATE
    HAMLIB_TEST_CLIENT="$<TARGET_FILE:cat_share_hamlib_client>")
  set_target_properties (test_cat_share_interop PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
  add_dependencies (test_cat_share_interop cat_share_hamlib_client)
  add_test (NAME test_cat_share_interop COMMAND $<TARGET_FILE:test_cat_share_interop>)
  set_tests_properties (test_cat_share_interop PROPERTIES TIMEOUT 60)
endif ()

add_executable (test_repeated_pcm_guard test_repeated_pcm_guard.cpp)
target_include_directories (test_repeated_pcm_guard PRIVATE ${CMAKE_SOURCE_DIR})
set_target_properties (test_repeated_pcm_guard PROPERTIES AUTOMOC OFF CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_repeated_pcm_guard COMMAND $<TARGET_FILE:test_repeated_pcm_guard>)

add_executable (test_qso_waterfall_recovery test_qso_waterfall_recovery.cpp)
target_compile_definitions (test_qso_waterfall_recovery PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_qso_waterfall_recovery Qt6::Test Qt6::Core)
add_test (NAME test_qso_waterfall_recovery COMMAND $<TARGET_FILE:test_qso_waterfall_recovery>)

add_executable (test_waterfall_signal_selection test_waterfall_signal_selection.cpp)
target_compile_definitions (test_waterfall_signal_selection PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_waterfall_signal_selection Qt6::Test Qt6::Core Qt6::Qml)
add_test (NAME test_waterfall_signal_selection COMMAND $<TARGET_FILE:test_waterfall_signal_selection>)

add_executable (test_panadapter_gpu_recovery test_panadapter_gpu_recovery.cpp)
target_compile_definitions (test_panadapter_gpu_recovery PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_panadapter_gpu_recovery Qt6::Test Qt6::Core)
add_test (NAME test_panadapter_gpu_recovery COMMAND $<TARGET_FILE:test_panadapter_gpu_recovery>)

add_executable (test_graphics_pipeline_cache test_graphics_pipeline_cache.cpp)
target_include_directories (test_graphics_pipeline_cache PRIVATE ${CMAKE_SOURCE_DIR}/src/ui)
target_compile_definitions (test_graphics_pipeline_cache PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_graphics_pipeline_cache Qt6::Test Qt6::Core)
add_test (NAME test_graphics_pipeline_cache COMMAND $<TARGET_FILE:test_graphics_pipeline_cache>)

add_executable (test_linux_graphics_safety test_linux_graphics_safety.cpp)
target_include_directories (test_linux_graphics_safety PRIVATE ${CMAKE_SOURCE_DIR}/src/ui)
target_compile_definitions (test_linux_graphics_safety PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_linux_graphics_safety PRIVATE Qt6::Test Qt6::Core)
set_target_properties (test_linux_graphics_safety PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_linux_graphics_safety COMMAND $<TARGET_FILE:test_linux_graphics_safety>)

add_executable (test_audio_mode_change_capture_policy test_audio_mode_change_capture_policy.cpp)
target_include_directories (test_audio_mode_change_capture_policy PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_definitions (test_audio_mode_change_capture_policy PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_audio_mode_change_capture_policy Qt6::Test Qt6::Core)
add_test (NAME test_audio_mode_change_capture_policy COMMAND $<TARGET_FILE:test_audio_mode_change_capture_policy>)

add_executable (test_liquid_glass_windows test_liquid_glass_windows.cpp)
target_compile_definitions (test_liquid_glass_windows PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_liquid_glass_windows Qt6::Test Qt6::Core)
add_test (NAME test_liquid_glass_windows COMMAND $<TARGET_FILE:test_liquid_glass_windows>)

add_executable (test_file_dialog_focus test_file_dialog_focus.cpp)
target_compile_definitions (test_file_dialog_focus PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_file_dialog_focus Qt6::Test Qt6::Core)
add_test (NAME test_file_dialog_focus COMMAND $<TARGET_FILE:test_file_dialog_focus>)

add_executable (test_cw_cat_speed_fallback test_cw_cat_speed_fallback.cpp)
target_compile_definitions (test_cw_cat_speed_fallback PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_cw_cat_speed_fallback Qt6::Test Qt6::Core)
add_test (NAME test_cw_cat_speed_fallback COMMAND $<TARGET_FILE:test_cw_cat_speed_fallback>)

add_executable (test_glass_theme_switch test_glass_theme_switch.cpp)
target_compile_definitions (test_glass_theme_switch PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_glass_theme_switch Qt6::Test Qt6::Quick Qt6::Qml)
add_test (NAME test_glass_theme_switch COMMAND $<TARGET_FILE:test_glass_theme_switch>)
set_tests_properties (test_glass_theme_switch PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

add_executable (test_cw_window test_cw_window.cpp)
target_compile_definitions (test_cw_window PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_cw_window Qt6::Test Qt6::Quick Qt6::Qml)
add_test (NAME test_cw_window COMMAND $<TARGET_FILE:test_cw_window>)
set_tests_properties (test_cw_window PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

add_executable (test_jtty_window test_jtty_window.cpp)
target_compile_definitions (test_jtty_window PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_jtty_window Qt6::Test Qt6::Quick Qt6::Qml)
add_test (NAME test_jtty_window COMMAND $<TARGET_FILE:test_jtty_window>)
set_tests_properties (test_jtty_window PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

add_executable (test_ssb_window_focus test_ssb_window_focus.cpp)
target_compile_definitions (test_ssb_window_focus PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_ssb_window_focus Qt6::Test Qt6::Quick Qt6::Qml)
add_test (NAME test_ssb_window_focus COMMAND $<TARGET_FILE:test_ssb_window_focus>)
set_tests_properties (test_ssb_window_focus PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Material")
add_test (NAME test_ssb_window_focus_fusion COMMAND $<TARGET_FILE:test_ssb_window_focus>)
set_tests_properties (test_ssb_window_focus_fusion PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Fusion")

add_executable (test_tx_dispatch_guard test_tx_dispatch_guard.cpp)
target_compile_definitions (test_tx_dispatch_guard PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_tx_dispatch_guard Qt6::Test Qt6::Core)
add_test (NAME test_tx_dispatch_guard COMMAND $<TARGET_FILE:test_tx_dispatch_guard>)

add_executable (test_ft8_auto_tx_decode_gate test_ft8_auto_tx_decode_gate.cpp)
target_include_directories (test_ft8_auto_tx_decode_gate PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_definitions (test_ft8_auto_tx_decode_gate PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_ft8_auto_tx_decode_gate Qt6::Test Qt6::Core)
add_test (NAME test_ft8_auto_tx_decode_gate COMMAND $<TARGET_FILE:test_ft8_auto_tx_decode_gate>)

add_executable (test_rigctl_dashboard_controls test_rigctl_dashboard_controls.cpp)
target_compile_definitions (test_rigctl_dashboard_controls PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_rigctl_dashboard_controls Qt6::Test Qt6::Core)
add_test (NAME test_rigctl_dashboard_controls COMMAND $<TARGET_FILE:test_rigctl_dashboard_controls>)

include_directories (
  ${CMAKE_CURRENT_BINARY_DIR}
  ${CMAKE_SOURCE_DIR}
  ${DECODIUM_SOURCE_DIRS}
  )

if (TARGET decodium_sstv_core)
  add_subdirectory (sstv)
endif ()

add_executable (test_qt_helpers
  test_qt_helpers.cpp
  ../Detector/MSK144DecodeWorker.cpp
  ../Sequencer/MessageTokenRules.cpp)
target_include_directories (test_qt_helpers PRIVATE ${PROJECT_BINARY_DIR})
target_link_libraries (test_qt_helpers wsjt_qt wsjt_cxx wsjt_fort Qt6::Test)
add_test (NAME test_qt_helpers COMMAND $<TARGET_FILE:test_qt_helpers>)
set_tests_properties (test_qt_helpers PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})

# Righe recenti di ALL.TXT in RAM per risolvere i nominativi <...> nel bridge.
add_executable (test_recent_alltxt_hash_index
  test_recent_alltxt_hash_index.cpp
  ../src/bridge/LegacyHashResolve.cpp
  ../src/bridge/DecodeUtcTime.cpp
  ../src/bridge/DecodeMessageNormalization.cpp
  ../Sequencer/MessageTokenRules.cpp)
target_include_directories (test_recent_alltxt_hash_index PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src/bridge ${PROJECT_BINARY_DIR})
# DecodeUtcTime.cpp usa ancora QDateTime con Qt::TimeSpec (deprecato in Qt 6.9).
target_compile_options (test_recent_alltxt_hash_index PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang>:-Wno-error=deprecated-declarations>)
target_link_libraries (test_recent_alltxt_hash_index wsjt_qt wsjt_cxx wsjt_fort Qt6::Test)
add_test (NAME test_recent_alltxt_hash_index COMMAND $<TARGET_FILE:test_recent_alltxt_hash_index>)

# QSettings riusati sul thread principale (src/radio/DecodiumSettingsPool.h).
add_executable (test_settings_pool test_settings_pool.cpp)
target_include_directories (test_settings_pool PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src/radio)
target_link_libraries (test_settings_pool Qt6::Test)
add_test (NAME test_settings_pool COMMAND $<TARGET_FILE:test_settings_pool>)

# Cartelle dati di questa istanza per i semi hash FT8/FT4 (log vivo su Windows).
add_executable (test_hash_seed_own_dirs test_hash_seed_own_dirs.cpp)
target_include_directories (test_hash_seed_own_dirs PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_hash_seed_own_dirs Qt6::Test)
add_test (NAME test_hash_seed_own_dirs COMMAND $<TARGET_FILE:test_hash_seed_own_dirs>)

# The stations that call CQ, from the logs of decodes (Detector/FtxStationLog.hpp).
add_executable (test_ftx_station_log test_ftx_station_log.cpp ../Detector/FtxStationLog.cpp)
target_include_directories (test_ftx_station_log PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_ftx_station_log Qt6::Test)
add_test (NAME test_ftx_station_log COMMAND $<TARGET_FILE:test_ftx_station_log>)

# FlexRadio nativo: VITA-49, annunci, stato, 24/12 kHz e il dialogo con una
# radio finta.
add_executable (test_flex_radio test_flex_radio.cpp
  ../src/net/DecoPortPacket.cpp
  ../src/net/RadioLink.h
  ../src/net/RemoteRadioLink.h
  ../src/net/flex/FlexVita.cpp
  ../src/net/flex/FlexTrace.cpp
  ../src/net/flex/FlexDiscovery.cpp
  ../src/net/flex/FlexApiClient.cpp
  ../src/net/flex/FlexNativeSend.cpp
  ../src/net/flex/FlexVitaStream.cpp
  ../src/net/flex/FlexVitaStream.h
  ../src/net/flex/FlexDiscovery.h
  ../src/net/flex/FlexApiClient.h
  ../src/net/flex/FlexRadioLink.cpp
  ../src/net/flex/FlexRadioLink.h
  ../src/net/flex/FlexRadioControls.cpp
  ../src/net/flex/FlexRadioControls.h
  ../src/net/flex/TunerGeniusLink.cpp
  ../src/net/flex/TunerGeniusLink.h)
target_include_directories (test_flex_radio PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src/net)
target_link_libraries (test_flex_radio Qt6::Test Qt6::Network)
if (WIN32)
  target_link_libraries (test_flex_radio winmm ws2_32)
endif ()
add_test (NAME test_flex_radio COMMAND $<TARGET_FILE:test_flex_radio>)
set_tests_properties (test_flex_radio PROPERTIES TIMEOUT 60)

# FlexRadio nativo: i controlli del pannello (potenza, ATU, NB, NR, AGC, filtri,
# profili, meter) provati senza una radio.
add_executable (test_flex_controls test_flex_controls.cpp
  ../src/net/flex/FlexTrace.cpp
  ../src/net/flex/FlexRadioControls.cpp
  ../src/net/flex/FlexRadioControls.h)
target_include_directories (test_flex_controls PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src/net)
target_link_libraries (test_flex_controls Qt6::Test)
add_test (NAME test_flex_controls COMMAND $<TARGET_FILE:test_flex_controls>)
set_tests_properties (test_flex_controls PROPERTIES TIMEOUT 60)

# Tuner Genius XL: il protocollo del costruttore provato contro un accordatore finto.
add_executable (test_tunergenius test_tunergenius.cpp
  ../src/net/flex/TunerGeniusLink.cpp
  ../src/net/flex/TunerGeniusLink.h
  tunergenius_fake.h)
target_include_directories (test_tunergenius PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src/net)
target_link_libraries (test_tunergenius Qt6::Test Qt6::Network)
add_test (NAME test_tunergenius COMMAND $<TARGET_FILE:test_tunergenius>)
set_tests_properties (test_tunergenius PROPERTIES TIMEOUT 90)

# Un FlexRadio simulato per provare l'applicazione intera (--lab-flex).
add_executable (flex_fake_radio EXCLUDE_FROM_ALL flex_fake_radio.cpp tunergenius_fake.h ../src/net/flex/FlexVita.cpp)
target_include_directories (flex_fake_radio PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (flex_fake_radio Qt6::Network)

# Interfacce di rete lette fuori dal thread principale (rotore, DecoPort).
add_executable (test_local_interfaces_cache test_local_interfaces_cache.cpp)
target_include_directories (test_local_interfaces_cache PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_local_interfaces_cache Qt6::Test Qt6::Network)
add_test (NAME test_local_interfaces_cache COMMAND $<TARGET_FILE:test_local_interfaces_cache>)

# Refresh dei semi hash FT4: dal log piu' importante, fino a fila piena.
add_executable (test_hash_seed_newest_first test_hash_seed_newest_first.cpp)
target_include_directories (test_hash_seed_newest_first PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_hash_seed_newest_first Qt6::Test)
add_test (NAME test_hash_seed_newest_first COMMAND $<TARGET_FILE:test_hash_seed_newest_first>)

# H04: TransceiverBase::set() must send the TX/split command when only the
# TX frequency changes and the RX frequency is already on target.
add_executable (test_transceiver_base_split test_transceiver_base_split.cpp)
target_include_directories (test_transceiver_base_split PRIVATE ${CMAKE_SOURCE_DIR} ${PROJECT_BINARY_DIR})
target_link_libraries (test_transceiver_base_split wsjt_qt wsjt_cxx wsjt_fort Qt6::Test)
add_test (NAME test_transceiver_base_split COMMAND $<TARGET_FILE:test_transceiver_base_split>)

add_executable (test_tci_recovery test_tci_recovery.cpp)
target_include_directories (test_tci_recovery PRIVATE ${CMAKE_SOURCE_DIR} ${PROJECT_BINARY_DIR})
target_link_libraries (test_tci_recovery wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::WebSockets)
add_test (NAME test_tci_recovery COMMAND $<TARGET_FILE:test_tci_recovery>)

# A no-hardware release contract: use the same Hamlib shared library linked by
# the package and verify the IC-7300 CAT model/capabilities Decodium exposes.
add_executable (test_hamlib_release_contract test_hamlib_release_contract.cpp)
target_link_libraries (test_hamlib_release_contract Qt6::Test Qt6::Core Hamlib::Hamlib)
add_test (NAME test_hamlib_release_contract COMMAND $<TARGET_FILE:test_hamlib_release_contract>)

# Issues #109 and #111: the real Hamlib FIFO feeds a simulated finite CW keyer.
# No serial port, network radio, audio device or RF transmission is used.
add_executable (test_cw_icom_buffer test_cw_icom_buffer.cpp)
target_link_libraries (test_cw_icom_buffer PRIVATE decodium_cw Qt6::Test Hamlib::Hamlib)
set_target_properties (test_cw_icom_buffer PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_cw_icom_buffer COMMAND $<TARGET_FILE:test_cw_icom_buffer>)
# Three real-time macros at 18 and 20 WPM take about 96 seconds.
set_tests_properties (test_cw_icom_buffer PROPERTIES TIMEOUT 160)

add_executable (test_cat_configuration_snapshot test_cat_configuration_snapshot.cpp)
target_link_libraries (test_cat_configuration_snapshot Qt6::Test Qt6::Core)
add_test (NAME test_cat_configuration_snapshot COMMAND $<TARGET_FILE:test_cat_configuration_snapshot>)

add_executable (test_cat_serial_open_safety test_cat_serial_open_safety.cpp)
target_include_directories (test_cat_serial_open_safety PRIVATE ${CMAKE_SOURCE_DIR})
target_compile_definitions (test_cat_serial_open_safety PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_cat_serial_open_safety Qt6::Test Qt6::Core)
add_test (NAME test_cat_serial_open_safety COMMAND $<TARGET_FILE:test_cat_serial_open_safety>)

add_executable (test_ft8_mycall_ap
  test_ft8_mycall_ap.cpp
  ../Detector/FT8DecodeWorker.cpp
  ../Decoder/decodedtext.cpp)
target_include_directories (test_ft8_mycall_ap PRIVATE ${PROJECT_BINARY_DIR})
target_compile_options (test_ft8_mycall_ap PRIVATE -include wsjtx_config.h)
target_link_libraries (test_ft8_mycall_ap wsjt_qt wsjt_cxx wsjt_fort Qt6::Test)
if (MINGW)
  # Il test decodifica sul thread principale: il decoder FT8 vuole lo stesso
  # stack grande dei thread di decodifica dell'app (con quello di default va
  # in overflow, 0xc00000fd, in workerApSnapshot).
  target_link_options (test_ft8_mycall_ap PRIVATE -Wl,--stack,67108864)
endif ()
add_test (NAME test_ft8_mycall_ap COMMAND $<TARGET_FILE:test_ft8_mycall_ap>)

add_executable (test_prime_monitor test_prime_monitor.cpp)
target_include_directories (test_prime_monitor PRIVATE ${CMAKE_SOURCE_DIR})
set_target_properties (test_prime_monitor PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_prime_monitor COMMAND $<TARGET_FILE:test_prime_monitor>)

add_executable (test_prime_history test_prime_history.cpp)
target_include_directories (test_prime_history PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_prime_history PRIVATE Qt6::Core)
set_target_properties (test_prime_history PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_prime_history COMMAND $<TARGET_FILE:test_prime_history>)

find_package (Threads REQUIRED)
add_executable (test_ft8_desk_pool test_ft8_desk_pool.cpp)
target_include_directories (test_ft8_desk_pool PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_ft8_desk_pool Qt6::Core Threads::Threads)
set_target_properties (test_ft8_desk_pool PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_ft8_desk_pool COMMAND $<TARGET_FILE:test_ft8_desk_pool>)
set_tests_properties (test_ft8_desk_pool PROPERTIES TIMEOUT 30)

add_executable (test_ft8_coherent test_ft8_coherent.cpp)
target_link_libraries (test_ft8_coherent wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_test (NAME test_ft8_coherent COMMAND $<TARGET_FILE:test_ft8_coherent>)

add_executable (test_qso_sequencer_rules
  test_qso_sequencer_rules.cpp
  ../Sequencer/QsoSequencerRules.cpp
  ../Sequencer/MessageTokenRules.cpp
  ../src/radio/Radio.cpp)
target_link_libraries (test_qso_sequencer_rules Qt6::Test Qt6::Core)
add_test (NAME test_qso_sequencer_rules COMMAND $<TARGET_FILE:test_qso_sequencer_rules>)

add_executable (test_radio_frequency_delta test_radio_frequency_delta.cpp)
target_link_libraries (test_radio_frequency_delta
  wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Core Qt6::Network)
add_test (NAME test_radio_frequency_delta COMMAND $<TARGET_FILE:test_radio_frequency_delta>)

add_executable (test_wsprnet_post
  test_wsprnet_post.cpp
  ../Network/wsprnet.cpp)
target_link_libraries (test_wsprnet_post Qt6::Test Qt6::Core Qt6::Network)
add_test (NAME test_wsprnet_post COMMAND $<TARGET_FILE:test_wsprnet_post>)

add_executable (ft4_snr_bench EXCLUDE_FROM_ALL ft4_snr_bench.cpp)
target_link_libraries (ft4_snr_bench wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_executable (ftx_residual_bench EXCLUDE_FROM_ALL ftx_residual_bench.cpp)
if (APPLE)
  target_link_libraries (ftx_residual_bench wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
else ()
  target_link_libraries (ftx_residual_bench
    "-Wl,--start-group" wsjt_qt wsjt_cxx "-Wl,--end-group" wsjt_fort Qt6::Core)
endif ()
add_executable (ft4_stage_compare ft4_stage_compare.cpp)
target_link_libraries (ft4_stage_compare wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)

add_executable (ft8_stage_compare ft8_stage_compare.cpp)
target_link_libraries (ft8_stage_compare wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
# The passes the application runs on every FT8 slot, on consecutive recordings.
add_executable (ft8_live_bench EXCLUDE_FROM_ALL
  ft8_live_bench.cpp
  ../Detector/FT4DecodeWorker.cpp
  ../Detector/FT8DecodeWorker.cpp
  ../Decoder/decodedtext.cpp)
target_include_directories (ft8_live_bench PRIVATE ${PROJECT_BINARY_DIR})
target_compile_options (ft8_live_bench PRIVATE -include wsjtx_config.h)
target_link_libraries (ft8_live_bench wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
if (MINGW)
  target_link_options (ft8_live_bench PRIVATE -Wl,--stack,67108864)
endif ()
add_executable (osd_vector_probe EXCLUDE_FROM_ALL osd_vector_probe.cpp)
target_link_libraries (osd_vector_probe wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_executable (ldpc_bp_vector_probe EXCLUDE_FROM_ALL ldpc_bp_vector_probe.cpp)
target_link_libraries (ldpc_bp_vector_probe wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_executable (wspr_osd_vector_probe EXCLUDE_FROM_ALL wspr_osd_vector_probe.c
  ${CMAKE_SOURCE_DIR}/lib/wsprd/osdwspr.c)
target_link_libraries (wspr_osd_vector_probe ${LIBM_LIBRARIES})
if (MINGW)
  target_link_options (ft8_stage_compare PRIVATE -Wl,--stack,67108864)
endif ()

# Riproduce fuori dall'app la corruzione di heap che si vede quando i thread
# di decodifica muoiono: senza GUI e senza radio, cosi' Dr. Memory ci gira
# sopra in pochi secondi invece di non arrivare nemmeno a decodificare.
add_executable (thread_churn_downsample thread_churn_downsample.cpp)
target_link_libraries (thread_churn_downsample wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
if (MINGW)
  target_link_options (thread_churn_downsample PRIVATE -Wl,--stack,67108864)
endif ()

add_executable (ft2_stage_compare ft2_stage_compare.cpp)
target_link_libraries (ft2_stage_compare wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
if (MINGW)
  target_link_options (ft2_stage_compare PRIVATE -Wl,--stack,67108864)
endif ()
add_dependencies (test_qt_helpers ft2_stage_compare)

# Collaudo isolato dell'elenco delle stazioni sentite e dei bit del mittente:
# non tocca il decoder, verifica solo che i bit dell'ipotesi coincidano con
# quelli che la catena gia' produce. Un a priori sbagliato non e' neutro,
# e' dannoso, quindi va dimostrato prima di collegarlo.
add_executable (ap_storico_test ap_storico_test.cpp)
target_link_libraries (ap_storico_test wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_dependencies (test_qt_helpers ap_storico_test)

add_executable (q65_stage_compare q65_stage_compare.cpp ../Detector/Q65DecodeWorker.cpp)
target_include_directories (q65_stage_compare PRIVATE ${PROJECT_BINARY_DIR})
target_link_libraries (q65_stage_compare wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)

add_executable (test_q65_decoder_continuity
  test_q65_decoder_continuity.cpp
  ../Detector/Q65DecodeWorker.cpp)
target_include_directories (test_q65_decoder_continuity PRIVATE ${PROJECT_BINARY_DIR})
target_link_libraries (test_q65_decoder_continuity wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Core)
add_test (NAME test_q65_decoder_continuity COMMAND $<TARGET_FILE:test_q65_decoder_continuity>)

add_executable (ft2_equalized_compare ft2_equalized_compare.cpp)
target_link_libraries (ft2_equalized_compare wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_dependencies (test_qt_helpers ft2_equalized_compare)

add_executable (ft2_make_test_wav ft2_make_test_wav.cpp)
target_link_libraries (ft2_make_test_wav wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_dependencies (test_qt_helpers ft2_make_test_wav)
add_executable (ft4_make_test_wav ft4_make_test_wav.cpp)
target_link_libraries (ft4_make_test_wav wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_dependencies (test_qt_helpers ft4_make_test_wav)
add_executable (ft8_make_test_wav ft8_make_test_wav.cpp)
target_link_libraries (ft8_make_test_wav wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_dependencies (test_qt_helpers ft8_make_test_wav)

# Banco del ricevitore asincrono FT2 (FT2 asincrono, fase F0): scene
# lunghe con trasmissioni a istanti casuali e simulazione del path vivo del
# bridge (timer 100 ms, finestra 3,75 s, single-flight, doppioni per slot).
add_executable (ft2_async_bench ft2_async_bench.cpp ../Detector/FT2DecodeWorker.cpp)
target_include_directories (ft2_async_bench PRIVATE ${PROJECT_BINARY_DIR})
target_compile_options (ft2_async_bench PRIVATE -include wsjtx_config.h)
target_link_libraries (ft2_async_bench wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
if (MINGW)
  target_link_options (ft2_async_bench PRIVATE -Wl,--stack,67108864)
endif ()

# F1: il ring del decode asincrono deve essere una copia contigua dell'audio.
add_executable (ft2_async_ring_test ft2_async_ring_test.cpp)
target_include_directories (ft2_async_ring_test PRIVATE ${CMAKE_SOURCE_DIR})
set_target_properties (ft2_async_ring_test PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME ft2_async_ring_test COMMAND ft2_async_ring_test)

# Raccolta dati per il riaddestramento del gate appreso di superldpc
# (SUPERLDPC-AI-SPEC-001 SS2b): messaggi FT2 noti attraverso la catena di
# decodifica vera, con verita' calcolata a mano (vedi ftx_ft2_rvec_c in
# FtxFt2Stage7.cpp) invece che sul canale AWGN sintetico del pacchetto di
# ricerca originale. Produce il dataset che train_gate.py si aspetta.
add_executable (ft2_gate_dump ft2_gate_dump.cpp)
target_link_libraries (ft2_gate_dump wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_dependencies (test_qt_helpers ft2_gate_dump)

# Stesso banco ma per FT8: pesi del gate separati (GATE_*_FT8 in
# gate_weights.hpp), canale e tipi di messaggio diversi da FT2.
add_executable (ft8_gate_dump ft8_gate_dump.cpp)
target_link_libraries (ft8_gate_dump wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
if (MINGW)
  target_link_options (ft8_gate_dump PRIVATE -Wl,--stack,67108864)
endif ()
add_dependencies (test_qt_helpers ft8_gate_dump)

# Quanto costa una chiamata al decoder LDPC al variare di quante parole porta:
# serve a decidere se vale la pena raggruppare piu' candidati di sincronismo
# nello stesso blocco (vedi lab/misure/20260910_corsie_batch.md).
add_executable (superldpc_batch_bench superldpc_batch_bench.cpp)
target_link_libraries (superldpc_batch_bench wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
if (MINGW)
  target_link_options (superldpc_batch_bench PRIVATE -Wl,--stack,67108864)
endif ()
add_dependencies (test_qt_helpers superldpc_batch_bench)

# Demodulazione iterativa (BICM-ID) per FT2: l'estrinseca del decodificatore
# torna al demodulatore, che pesa le ipotesi di tono anche per l'altro bit
# dello stesso simbolo. Il braccio "genio" (a priori perfetta) e' il limite
# superiore e dice se vale la pena portarlo dentro Stage7.
# Lo stesso, ma per FT8 e solo il braccio "genio": serve a sapere quanto vale
# il massimo teorico prima di rifare su FT8 l'anello completo gia' misurato
# (e trovato poco redditizio) su FT2.
add_executable (ft8_bicm_genie ft8_bicm_genie.cpp)
target_link_libraries (ft8_bicm_genie wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
if (DECODIUM_SUPERLDPC_X86_TARGET AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options (ft8_bicm_genie PRIVATE -mavx2 -mfma)
elseif (DECODIUM_SUPERLDPC_X86_TARGET AND MSVC)
  target_compile_options (ft8_bicm_genie PRIVATE /arch:AVX2)
endif ()
if (MINGW)
  target_link_options (ft8_bicm_genie PRIVATE -Wl,--stack,67108864)
endif ()
add_dependencies (test_qt_helpers ft8_bicm_genie)

add_executable (ft2_bicm_id ft2_bicm_id.cpp)
target_link_libraries (ft2_bicm_id wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
# Include ft2_decoder.hpp direttamente (servono i posteriori del min-sum), e
# senza AVX2 MinSumV3 diventa un alias della versione scalare, che non ha
# set_alpha: stessi flag che la produzione da' a decodium_bridge.cpp.
if (DECODIUM_SUPERLDPC_X86_TARGET AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options (ft2_bicm_id PRIVATE -mavx2 -mfma)
elseif (DECODIUM_SUPERLDPC_X86_TARGET AND MSVC)
  target_compile_options (ft2_bicm_id PRIVATE /arch:AVX2)
endif ()
add_dependencies (test_qt_helpers ft2_bicm_id)

# Vettori .llr dal demodulatore 4-GFSK vero: tutti quelli in lab/data sono
# sintetici (gen_test.py, BPSK/AWGN con LLR esatti). Servono ai banchi del
# laboratorio (ml_gap2, gate_stats) per misurare sul canale che c'e' davvero.
add_executable (ft2_llr_vectors ft2_llr_vectors.cpp)
target_link_libraries (ft2_llr_vectors wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_dependencies (test_qt_helpers ft2_llr_vectors)

# Decide llr_clip (2 o 2,5) sul demodulatore 4-GFSK vero invece che sul canale
# AWGN/BPSK sintetico: il taglio serve contro l'interferenza impulsiva, che il
# banco sintetico non ha, quindi li' se ne vedeva solo il costo.
add_executable (ft2_llr_clip_bench ft2_llr_clip_bench.cpp)
target_link_libraries (ft2_llr_clip_bench wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_dependencies (test_qt_helpers ft2_llr_clip_bench)

# Banco e collaudo della ricerca OSD sul codice (174,77) e del gate a margine
# di superldpc (DECODIUM_LDPC_K77, spento di default nel programma). Facoltativo
# e fuori dalle librerie del progetto: compila da se' il bridge con le stesse
# opzioni della build x86 e definisce i pochi simboli che gli servono, quindi
# gira solo su una CPU con AVX2. `selftest=1` e' l'unico collaudo delle 14
# righe della CRC-14 e della ricerca (174,77).
option (DECODIUM_BUILD_SUPERLDPC_K77_BENCH
  "Build tests/tools/superldpc_k77_bench and register its selftest (x86-64 with AVX2 only)" OFF)
if (DECODIUM_BUILD_SUPERLDPC_K77_BENCH AND DECODIUM_SUPERLDPC_X86_TARGET
    AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_executable (superldpc_k77_bench tools/superldpc_k77_bench.cpp
    ${PROJECT_SOURCE_DIR}/Detector/superldpc/decodium_bridge.cpp
    ${PROJECT_SOURCE_DIR}/Detector/FtxLdpc.cpp
    ${PROJECT_SOURCE_DIR}/lib/crc14.cpp
    ${PROJECT_SOURCE_DIR}/lib/crc13.cpp)
  set_target_properties (superldpc_k77_bench PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
  target_include_directories (superldpc_k77_bench PRIVATE ${PROJECT_SOURCE_DIR})
  target_compile_definitions (superldpc_k77_bench PRIVATE SUPERLDPC_HAVE_GATE_WEIGHTS=1)
  target_compile_options (superldpc_k77_bench PRIVATE -O3 -mavx2 -mfma)
  find_package (Threads REQUIRED)
  target_link_libraries (superldpc_k77_bench Boost::boost Threads::Threads)
  add_test (NAME superldpc_k77_selftest COMMAND $<TARGET_FILE:superldpc_k77_bench> selftest=1)
endif ()

add_executable (test_tx_pipeline test_tx_pipeline.cpp)
target_link_libraries (test_tx_pipeline wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
if (MINGW)
  # Same large stack frames as test_ftx_weak_decode.
  target_link_options (test_tx_pipeline PRIVATE -Wl,--stack,67108864)
endif ()
add_test (NAME test_tx_pipeline COMMAND $<TARGET_FILE:test_tx_pipeline>)

add_executable (test_bridge_txwave_real_ab test_bridge_txwave_real_ab.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxWave.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxTimingMath.cpp)
target_compile_definitions (test_bridge_txwave_real_ab PRIVATE DECODIUM_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
target_link_libraries (test_bridge_txwave_real_ab wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_test (NAME test_bridge_txwave_real_ab COMMAND $<TARGET_FILE:test_bridge_txwave_real_ab>)

add_executable (test_jt65_native_decode test_jt65_native_decode.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxWave.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxTimingMath.cpp)
target_link_libraries (test_jt65_native_decode wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_test (NAME test_jt65_native_decode COMMAND $<TARGET_FILE:test_jt65_native_decode>)

add_executable (test_legacyjt_audio_window_ab test_legacyjt_audio_window_ab.cpp
  ${PROJECT_SOURCE_DIR}/Detector/LegacyJtDecodeWorker.cpp
  ${PROJECT_SOURCE_DIR}/Detector/LegacyJtDecodeWorker.hpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxWave.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxTimingMath.cpp)
target_link_libraries (test_legacyjt_audio_window_ab wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_test (NAME test_legacyjt_audio_window_ab COMMAND $<TARGET_FILE:test_legacyjt_audio_window_ab>)

add_executable (test_jt65_cabi_audio test_jt65_cabi_audio.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxWave.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxTimingMath.cpp)
target_link_libraries (test_jt65_cabi_audio wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_test (NAME test_jt65_cabi_audio COMMAND $<TARGET_FILE:test_jt65_cabi_audio>)

add_executable (test_jt9_narrow_audio_window test_jt9_narrow_audio_window.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxWave.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxTimingMath.cpp)
target_link_libraries (test_jt9_narrow_audio_window wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_test (NAME test_jt9_narrow_audio_window COMMAND $<TARGET_FILE:test_jt9_narrow_audio_window>)

add_executable (test_legacy_shared_audio_reset test_legacy_shared_audio_reset.cpp)
target_include_directories (test_legacy_shared_audio_reset PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_legacy_shared_audio_reset wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_test (NAME test_legacy_shared_audio_reset COMMAND $<TARGET_FILE:test_legacy_shared_audio_reset>)

add_executable (test_jt9_wide_audio_ab test_jt9_wide_audio_ab.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxWave.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxTimingMath.cpp)
target_link_libraries (test_jt9_wide_audio_ab wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_test (NAME test_jt9_wide_audio_ab COMMAND $<TARGET_FILE:test_jt9_wide_audio_ab>)

add_executable (test_bridge_txpolicy_ab test_bridge_txpolicy_ab.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxPolicy.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxTimingMath.cpp)
target_link_libraries (test_bridge_txpolicy_ab Qt6::Core)
add_test (NAME test_bridge_txpolicy_ab COMMAND $<TARGET_FILE:test_bridge_txpolicy_ab>)

add_executable (test_bridge_txpcm_ab test_bridge_txpcm_ab.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxPcm.cpp)
target_link_libraries (test_bridge_txpcm_ab Qt6::Core Qt6::Multimedia)
add_test (NAME test_bridge_txpcm_ab COMMAND $<TARGET_FILE:test_bridge_txpcm_ab>)

add_executable (test_bridge_txformat_ab test_bridge_txformat_ab.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxFormat.cpp)
target_link_libraries (test_bridge_txformat_ab Qt6::Core Qt6::Multimedia)
if (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options (test_bridge_txformat_ab PRIVATE -Wno-deprecated-declarations)
endif ()
add_test (NAME test_bridge_txformat_ab COMMAND $<TARGET_FILE:test_bridge_txformat_ab>)

add_executable (test_ptt_transition_policy test_ptt_transition_policy.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxPolicy.cpp
  ${PROJECT_SOURCE_DIR}/src/bridge/DecodiumBridgeTxTimingMath.cpp)
target_link_libraries (test_ptt_transition_policy Qt6::Test Qt6::Core)
add_test (NAME test_ptt_transition_policy COMMAND $<TARGET_FILE:test_ptt_transition_policy>)

add_executable (test_net_rig_ptt_monitor test_net_rig_ptt_monitor.cpp)
target_link_libraries (test_net_rig_ptt_monitor Qt6::Test Qt6::Core Qt6::Network)
add_test (NAME test_net_rig_ptt_monitor COMMAND $<TARGET_FILE:test_net_rig_ptt_monitor>)

add_executable (test_mam_tx_payload_policy test_mam_tx_payload_policy.cpp)
target_compile_definitions (test_mam_tx_payload_policy
  PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_mam_tx_payload_policy Qt6::Test Qt6::Core)
add_test (NAME test_mam_tx_payload_policy COMMAND $<TARGET_FILE:test_mam_tx_payload_policy>)

add_executable (test_fox_elastic_cycle test_fox_elastic_cycle.cpp)
target_include_directories (test_fox_elastic_cycle PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_fox_elastic_cycle Qt6::Test Qt6::Core)
add_test (NAME test_fox_elastic_cycle COMMAND $<TARGET_FILE:test_fox_elastic_cycle>)

add_executable (test_fox_power_budget test_fox_power_budget.cpp)
target_include_directories (test_fox_power_budget PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_fox_power_budget Qt6::Test Qt6::Core)
add_test (NAME test_fox_power_budget COMMAND $<TARGET_FILE:test_fox_power_budget>)

add_executable (fox_power_budget_cli fox_power_budget_cli.cpp)
target_include_directories (fox_power_budget_cli PRIVATE ${CMAKE_SOURCE_DIR})

add_executable (test_audio_sink_tx_gate
  test_audio_sink_tx_gate.cpp
  ../Audio/AudioDevice.cpp
  ../src/bridge/DecodiumAudioSink.h)
target_link_libraries (test_audio_sink_tx_gate Qt6::Test Qt6::Core)
add_test (NAME test_audio_sink_tx_gate COMMAND $<TARGET_FILE:test_audio_sink_tx_gate>)

add_executable (test_direct_streaming_waterfall_ab test_direct_streaming_waterfall_ab.cpp)
target_include_directories (test_direct_streaming_waterfall_ab PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_direct_streaming_waterfall_ab Qt6::Core)
add_test (NAME test_direct_streaming_waterfall_ab COMMAND $<TARGET_FILE:test_direct_streaming_waterfall_ab>)

add_executable (test_compact_decode_key_set test_compact_decode_key_set.cpp
  ${CMAKE_SOURCE_DIR}/src/bridge/CompactDecodeKeySet.cpp)
target_include_directories (test_compact_decode_key_set PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_compact_decode_key_set Qt6::Test Qt6::Core)
add_test (NAME test_compact_decode_key_set COMMAND $<TARGET_FILE:test_compact_decode_key_set>)

add_executable (test_alc_calibration test_alc_calibration.cpp
  ../src/bridge/AlcCalibrationMath.h)
target_link_libraries (test_alc_calibration Qt6::Test Qt6::Core)
add_test (NAME test_alc_calibration COMMAND $<TARGET_FILE:test_alc_calibration>)

add_executable (test_rtty_rx_recovery test_rtty_rx_recovery.cpp)
target_link_libraries (test_rtty_rx_recovery Qt6::Test Qt6::Core)
add_test (NAME test_rtty_rx_recovery COMMAND $<TARGET_FILE:test_rtty_rx_recovery>)

add_executable (test_auto_cq_call_policy test_auto_cq_call_policy.cpp)
target_link_libraries (test_auto_cq_call_policy Qt6::Test Qt6::Core)
add_test (NAME test_auto_cq_call_policy COMMAND $<TARGET_FILE:test_auto_cq_call_policy>)

add_executable (test_caller_scoring test_caller_scoring.cpp)
target_link_libraries (test_caller_scoring Qt6::Test Qt6::Core)
add_test (NAME test_caller_scoring COMMAND $<TARGET_FILE:test_caller_scoring>)

add_executable (test_native_decode_secondary_work test_native_decode_secondary_work.cpp)
target_link_libraries (test_native_decode_secondary_work Qt6::Test Qt6::Core)
add_test (NAME test_native_decode_secondary_work COMMAND $<TARGET_FILE:test_native_decode_secondary_work>)

add_executable (test_rtty_rig_mode_state test_rtty_rig_mode_state.cpp)
target_link_libraries (test_rtty_rig_mode_state Qt6::Test Qt6::Core)
add_test (NAME test_rtty_rig_mode_state COMMAND $<TARGET_FILE:test_rtty_rig_mode_state>)

add_executable (test_amplifier_telemetry test_amplifier_telemetry.cpp
                ../src/radio/DecodiumAmplifier.cpp)
target_include_directories (test_amplifier_telemetry PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_amplifier_telemetry Qt6::Test Qt6::Core Qt6::SerialPort)
add_test (NAME test_amplifier_telemetry COMMAND $<TARGET_FILE:test_amplifier_telemetry>)

add_executable (test_station_telemetry_codec test_station_telemetry_codec.cpp
                ../src/radio/StationTelemetryCodec.cpp)
target_include_directories (test_station_telemetry_codec PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_station_telemetry_codec Qt6::Test Qt6::Core)
add_test (NAME test_station_telemetry_codec COMMAND $<TARGET_FILE:test_station_telemetry_codec>)

add_executable(test_settings_profile_restart test_settings_profile_restart.cpp)
target_link_libraries(test_settings_profile_restart Qt6::Test Qt6::Core)
target_compile_definitions(test_settings_profile_restart PRIVATE
  SETTINGS_AUDIT_KEYS="${CMAKE_CURRENT_SOURCE_DIR}/settings_audit_keys.json")
add_test(NAME test_settings_profile_restart COMMAND $<TARGET_FILE:test_settings_profile_restart>)

add_executable (test_qmx_telemetry test_qmx_telemetry.cpp)
target_link_libraries (test_qmx_telemetry Qt6::Test Qt6::Core)
add_test (NAME test_qmx_telemetry COMMAND $<TARGET_FILE:test_qmx_telemetry>)

if (TARGET decortty_app)
  add_executable (test_decortty_tx test_decortty_tx.cpp)
  target_link_libraries (test_decortty_tx decortty_app Qt6::Test Qt6::Core)
  target_compile_definitions (test_decortty_tx
    PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  set_target_properties (test_decortty_tx PROPERTIES
    CXX_STANDARD 20
    CXX_STANDARD_REQUIRED ON)
  add_test (NAME test_decortty_tx COMMAND $<TARGET_FILE:test_decortty_tx>)
endif ()

add_executable (test_decodium_update_support test_decodium_update_support.cpp)
target_link_libraries (test_decodium_update_support Qt6::Test Qt6::Core)
add_test (NAME test_decodium_update_support COMMAND $<TARGET_FILE:test_decodium_update_support>)

add_executable (test_decodium_updater test_decodium_updater.cpp
  ../src/app/DecodiumUpdater.cpp ../src/app/DecodiumUpdater.hpp)
target_link_libraries (test_decodium_updater Qt6::Test Qt6::Core Qt6::Gui Qt6::Network)
add_test (NAME test_decodium_updater COMMAND $<TARGET_FILE:test_decodium_updater>)

add_executable (test_adif_export_sanitizer
  test_adif_export_sanitizer.cpp
  ../src/bridge/AdifExportSanitizer.cpp
  ../src/bridge/AdifExportSanitizer.h)
target_link_libraries (test_adif_export_sanitizer Qt6::Test Qt6::Core)
add_test (NAME test_adif_export_sanitizer COMMAND $<TARGET_FILE:test_adif_export_sanitizer>)

add_executable (test_adif_udp_payload test_adif_udp_payload.cpp)
target_link_libraries (test_adif_udp_payload Qt6::Test Qt6::Core Qt6::Network)
add_test (NAME test_adif_udp_payload COMMAND $<TARGET_FILE:test_adif_udp_payload>)

add_executable (test_jt4_roundtrip test_jt4_roundtrip.cpp)
target_link_libraries (test_jt4_roundtrip wsjt_qt wsjt_cxx Qt6::Core)
add_test (NAME test_jt4_roundtrip COMMAND $<TARGET_FILE:test_jt4_roundtrip>)

add_executable (test_sota_spot_tracker test_sota_spot_tracker.cpp ../src/services/SotaSpotTracker.cpp ../src/services/SotaSpotTracker.h)
target_link_libraries (test_sota_spot_tracker Qt6::Test Qt6::Network Qt6::Core)
add_test (NAME test_sota_spot_tracker COMMAND test_sota_spot_tracker)

add_executable (test_dx_cluster_band test_dx_cluster_band.cpp ../src/services/DecodiumDxCluster.cpp)
target_link_libraries (test_dx_cluster_band Qt6::Test Qt6::Network Qt6::Core)
add_test (NAME test_dx_cluster_band COMMAND $<TARGET_FILE:test_dx_cluster_band>)

add_executable (test_decolog_cluster_link test_decolog_cluster_link.cpp
  ../src/services/DecodiumDxCluster.cpp ../Network/DecodiumDecoLogLink.cpp ../Network/DecodiumDecoLogLink.h)
target_include_directories (test_decolog_cluster_link PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_decolog_cluster_link Qt6::Test Qt6::Network Qt6::Core)
add_test (NAME test_decolog_cluster_link COMMAND $<TARGET_FILE:test_decolog_cluster_link>)

add_executable (test_map_layer_service
  test_map_layer_service.cpp
  ../src/services/MapIntelligenceService.cpp
  ../src/services/MapIntelligenceService.h
  ../src/services/MapBaseMapService.cpp
  ../src/services/MapBaseMapService.h
  ../src/services/MapPskFeedService.cpp
  ../src/services/MapPskFeedService.h
  ../src/services/MapOperationsService.cpp
  ../src/services/MapOperationsService.h
  ../src/services/RotatorService.cpp
  ../src/services/RotatorService.h
  ../src/services/MapExternalOverlayService.cpp
  ../src/services/MapExternalOverlayService.h
  ../src/services/DxccLookup.cpp
  ../src/services/DxccLookup.h
  ../src/services/MapLayerModel.cpp
  ../src/services/MapLayerModel.h)
target_link_libraries (test_map_layer_service Qt6::Test Qt6::Core Qt6::Gui Qt6::Network Qt6::Sql Qt6::Concurrent)
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  # Source properties from the parent directory do not propagate to this
  # regression target. Match its targeted GCC/Qt false-positive exception.
  set_source_files_properties (../src/services/MapIntelligenceService.cpp PROPERTIES
    COMPILE_FLAGS "-Wno-error=stringop-overflow")
endif ()
qt_add_resources (test_map_layer_service test_map_layer_service_award_resources
  PREFIX "/"
  BASE "${CMAKE_SOURCE_DIR}/resources/map"
  FILES
    "${CMAKE_SOURCE_DIR}/resources/map/decodium-awards-catalog.json"
  )
add_test (NAME test_map_layer_service COMMAND $<TARGET_FILE:test_map_layer_service>)
# MapIntelligenceService resolves the bundled DXCC database next to the
# executable at runtime.  Make the test self-contained when CI builds only the
# regression-test aggregate (rather than decodium_qml, which normally copies
# this runtime file into the build tree).
add_custom_command (TARGET test_map_layer_service POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different
    "${CMAKE_SOURCE_DIR}/resources/runtime/cty.dat"
    "$<TARGET_FILE_DIR:test_map_layer_service>/cty.dat"
  COMMENT "Copying cty.dat beside test_map_layer_service")

# Migrazioni incrementali del database della mappa: stesso risultato delle
# istruzioni originali su tutte le righe. Include il sorgente del servizio per
# raggiungere openMapDatabase, che e' interna.
add_executable (test_map_db_migrations
  test_map_db_migrations.cpp
  ../src/services/MapIntelligenceService.h
  ../src/services/MapBaseMapService.cpp
  ../src/services/MapPskFeedService.cpp
  ../src/services/MapOperationsService.cpp
  ../src/services/RotatorService.cpp
  ../src/services/MapExternalOverlayService.cpp
  ../src/services/DxccLookup.cpp
  ../src/services/MapLayerModel.cpp)
target_include_directories (test_map_db_migrations PRIVATE ${CMAKE_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src/services)
target_link_libraries (test_map_db_migrations Qt6::Test Qt6::Core Qt6::Gui Qt6::Network Qt6::Sql Qt6::Concurrent)
if (CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  set_source_files_properties (test_map_db_migrations.cpp PROPERTIES
    COMPILE_FLAGS "-Wno-error=stringop-overflow")
endif ()
add_test (NAME test_map_db_migrations COMMAND $<TARGET_FILE:test_map_db_migrations>)

# Banco (non e' un test): I/O e CPU del database della mappa con decodifiche
# FT8 vere su una copia di un database reale. Vedi bench_map_database.cpp.
add_executable (bench_map_database EXCLUDE_FROM_ALL
  bench_map_database.cpp
  ../src/services/MapIntelligenceService.cpp
  ../src/services/MapBaseMapService.cpp
  ../src/services/MapPskFeedService.cpp
  ../src/services/MapOperationsService.cpp
  ../src/services/RotatorService.cpp
  ../src/services/MapExternalOverlayService.cpp
  ../src/services/DxccLookup.cpp
  ../src/services/MapLayerModel.cpp)
target_include_directories (bench_map_database PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (bench_map_database Qt6::Core Qt6::Gui Qt6::Network Qt6::Sql Qt6::Concurrent)
qt_add_resources (bench_map_database bench_map_database_award_resources
  PREFIX "/"
  BASE "${CMAKE_SOURCE_DIR}/resources/map"
  FILES
    "${CMAKE_SOURCE_DIR}/resources/map/decodium-awards-catalog.json"
  )

add_executable (test_sgp4
  test_sgp4.cpp
  ../src/services/satellite/sgp4/SGP4.cpp
  ../src/services/satellite/sgp4/SGP4.h)
target_link_libraries (test_sgp4 Qt6::Test Qt6::Core)
add_test (NAME test_sgp4 COMMAND $<TARGET_FILE:test_sgp4>)

add_executable (test_rotator_service
  test_rotator_service.cpp
  ../src/services/RotatorService.cpp
  ../src/services/RotatorService.h)
target_link_libraries (test_rotator_service Qt6::Test Qt6::Core Qt6::Gui Qt6::Network)
add_test (NAME test_rotator_service COMMAND $<TARGET_FILE:test_rotator_service>)

add_executable (test_cat4om_manager
  test_cat4om_manager.cpp
  ../src/radio/DecodiumCat4OmManager.cpp
  ../src/radio/DecodiumCat4OmManager.h)
target_link_libraries (test_cat4om_manager Qt6::Test Qt6::Core Qt6::Network Qt6::WebSockets)
add_test (NAME test_cat4om_manager COMMAND $<TARGET_FILE:test_cat4om_manager>)

add_executable (test_cat_native_migration test_cat_native_migration.cpp)
target_include_directories (test_cat_native_migration PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_cat_native_migration Qt6::Test Qt6::Core)
add_test (NAME test_cat_native_migration COMMAND $<TARGET_FILE:test_cat_native_migration>)

add_executable (test_decoport_rig_driver_thread
  test_decoport_rig_driver_thread.cpp
  ../src/net/DecoPortRigDriver.cpp
  ../src/net/DecoPortRigDriver.h
  ../src/net/DecoPortSerialLine.cpp
  ../src/net/DecoPortSerialLine.h
  ../src/net/DecodiumSerialPortRegistry.cpp
  ../src/net/DecodiumSerialPortRegistry.h)
target_link_libraries (test_decoport_rig_driver_thread
  Qt6::Test Qt6::Core Qt6::Network Qt6::SerialPort Hamlib::Hamlib)
add_test (NAME test_decoport_rig_driver_thread
  COMMAND $<TARGET_FILE:test_decoport_rig_driver_thread>)

# Decolink: pacchetti HFGW v2, login, relay finto in locale, audio a 12 kHz, CAT, TX.
add_executable (test_decolink_link
  test_decolink_link.cpp
  ../src/net/DecolinkLink.cpp
  ../src/net/DecolinkLink.h
  ../src/net/DecolinkPacket.h
  ../src/net/DecoPortPacket.cpp
  ../src/net/DecoPortPacket.h
  ../src/net/RadioLink.h
  ../src/net/RemoteRadioLink.h)
target_include_directories (test_decolink_link PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_decolink_link Qt6::Test Qt6::Core Qt6::Network)
add_test (NAME test_decolink_link COMMAND $<TARGET_FILE:test_decolink_link>)

add_executable (test_udp_client_id test_udp_client_id.cpp)
target_link_libraries (test_udp_client_id wsjt_qt Qt6::Test Qt6::Network Qt6::Core)
add_test (NAME test_udp_client_id COMMAND $<TARGET_FILE:test_udp_client_id>)

add_executable (test_ftx_weak_decode test_ftx_weak_decode.cpp)
add_executable (test_custom_cq_persistence test_custom_cq_persistence.cpp)
target_link_libraries (test_custom_cq_persistence Qt6::Test Qt6::Core)
target_compile_definitions (test_custom_cq_persistence PRIVATE DECODIUM_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test (NAME test_custom_cq_persistence COMMAND $<TARGET_FILE:test_custom_cq_persistence>)
add_executable (test_q65_doppler test_q65_doppler.cpp
  ../src/services/Q65DopplerTracker.cpp ../src/services/Q65DopplerTracker.h)
target_link_libraries (test_q65_doppler wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Quick Qt6::Qml)
target_compile_definitions (test_q65_doppler PRIVATE DECODIUM_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test (NAME test_q65_doppler COMMAND $<TARGET_FILE:test_q65_doppler>)
set_tests_properties (test_q65_doppler PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;QT_QUICK_CONTROLS_STYLE=Material")
target_link_libraries (test_ftx_weak_decode wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
if (MINGW)
  # The offline FT8 stage uses large stack frames, as does ft8_stage_compare.
  target_link_options (test_ftx_weak_decode PRIVATE -Wl,--stack,67108864)
endif ()
add_test (NAME test_ftx_weak_decode COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
add_test (NAME test_ft8_strong_reports COMMAND $<TARGET_FILE:test_ftx_weak_decode> --check-ft8-reports)
add_test (NAME test_ft8_adjacent_reports COMMAND $<TARGET_FILE:test_ftx_weak_decode> --check-ft8-adjacent-reports)
add_test (NAME test_ft8_negative_dt COMMAND $<TARGET_FILE:test_ftx_weak_decode> --check-ft8-negative-dt)
set_tests_properties (test_ft8_adjacent_reports test_ft8_negative_dt PROPERTIES ENVIRONMENT "DECODIUM_FT8_TEST_BLIND=1")
add_test (NAME test_ft24_reports COMMAND $<TARGET_FILE:test_ftx_weak_decode> --check-ft24-reports)
set_tests_properties (test_ft24_reports PROPERTIES ENVIRONMENT
  "DECODIUM_FT4_FORCE_HARVEST_GRID=1;DECODIUM_FT4_DISABLE_HARVEST_GRID=0;DECODIUM_FT4_SYNC2D=0;DECODIUM_FT2_SYNC2D=1")
add_test (NAME test_ft2_recovery_reports COMMAND $<TARGET_FILE:test_ftx_weak_decode> --check-ft2-recovery-reports)
set_tests_properties (test_ft2_recovery_reports PROPERTIES ENVIRONMENT
  "DECODIUM_FT2_ACCUMULO_BANCO=1;DECODIUM_FT2_SYNC2D=1")
add_test (NAME test_ft2_independent_trials COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
add_test (NAME test_ft2_narrow_noise COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
add_test (NAME test_ft2_phase_accum COMMAND $<TARGET_FILE:test_ftx_weak_decode> --check-ft2-phase-accum)
add_test (NAME test_ft2_primesync COMMAND $<TARGET_FILE:test_ftx_weak_decode> --check-ft2-primesync)
# Single-slot regressions. The first six require the alternate timing peak.
function(add_ft2_v4_case seed snr hz ms message)
  set(name test_ft2_v4_${seed})
  add_test(NAME ${name} COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
  set_tests_properties(${name} PROPERTIES ENVIRONMENT
    "DECODIUM_FT2_PRIMESYNC_V4=1;DECODIUM_FT2_SYNC2D=1;DECODIUM_FT2_ACCUMULO=0;DECODIUM_FT2_LOCAL_NOISE=1;DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=1;DECODIUM_WEAK_TEST_FT2_SNR=${snr};DECODIUM_WEAK_TEST_MESSAGE=${message};FT2_BENCH_SEED_OFFSET=${seed};FT2_BENCH_OFFSET_HZ=${hz};FT2_BENCH_OFFSET_MS=${ms};FT2_BENCH_RADIUS_HZ=150;FT2_BENCH_REPEATS=1;FT2_BENCH_SINGLE_SLOT=1;${ARGN}")
endfunction()
add_ft2_v4_case(7300036 -17 -1 -90 "CQ JA1ABC PM95")
add_ft2_v4_case(7300214 -17 -3  30 "CQ G4ABC IO91")
add_ft2_v4_case(7300667 -18  1  30 "CQ G4ABC IO91")
add_ft2_v4_case(7300878 -17  3 -90 "JA1ABC G4ABC RR73")
add_ft2_v4_case(7300966 -17  1 -30 "JA1ABC G4ABC RR73")
add_ft2_v4_case(7301087 -17  3  30 "JA1ABC G4ABC RR73")
# A high soft distance alone must not reject this genuine unassisted RR73.
add_ft2_v4_case(7300825 -17 -1 -90 "JA1ABC G4ABC RR73")
set(ft2_v4_calls "FT2_BENCH_MYCALL=W1AW;FT2_BENCH_DXCALL=N0ABC")
add_ft2_v4_case(8400000 -17 -2 -60 "W1AW N0ABC -12"  ${ft2_v4_calls} FT2_BENCH_PROGRESS=1)
add_ft2_v4_case(8400301 -17 -2 -60 "W1AW N0ABC R-15" ${ft2_v4_calls} FT2_BENCH_PROGRESS=2)
add_ft2_v4_case(8400600 -17 -2 -60 "W1AW N0ABC RR73" ${ft2_v4_calls} FT2_BENCH_PROGRESS=3)
add_ft2_v4_case(8400901 -17 -2 -60 "W1AW N0ABC 73"   ${ft2_v4_calls} FT2_BENCH_PROGRESS=4)
add_ft2_v4_case(9101500 -17 0 0 "W1AW N0ABC 73" ${ft2_v4_calls} FT2_BENCH_PROGRESS=4 FT2_BENCH_NOISE_ONLY=1)
# A miss is acceptable at the sensitivity limit, an unrelated message is not.
add_ft2_v4_case(6200740 -16 0 0 "K1ABC W9XYZ -12" DECODIUM_WEAK_TEST_ACCEPT_MISS=1)
add_ft2_v4_case(11026289 -17 -2 60 "G4ABC JA1ABC R-15" DECODIUM_WEAK_TEST_ACCEPT_MISS=1
  FT2_BENCH_MYCALL=G4ABC FT2_BENCH_DXCALL=JA1ABC FT2_BENCH_PROGRESS=2)
add_ft2_v4_case(11099742 -18 0 -60 "G4ABC JA1ABC 73" DECODIUM_WEAK_TEST_ACCEPT_MISS=1
  FT2_BENCH_MYCALL=G4ABC FT2_BENCH_DXCALL=JA1ABC FT2_BENCH_PROGRESS=4)
add_ft2_v4_case(11002863 -17 -2 -60 "W1AW N0ABC RR73" ${ft2_v4_calls}
  FT2_BENCH_PROGRESS=3 FT2_BENCH_NOISE_ONLY=1)
add_ft2_v4_case(11041773 -15 0 0 "K1ABC G4ABC R-11" DECODIUM_WEAK_TEST_ACCEPT_MISS=1
  FT2_BENCH_MYCALL=K1ABC FT2_BENCH_DXCALL=G4ABC FT2_BENCH_PROGRESS=2
  FT2_BENCH_INTERFERER_HZ=0 FT2_BENCH_INTERFERER_SNR=-9 FT2_BENCH_INTERFERER_PHASE_DEG=90
  FT2_BENCH_REQUIRE_INTERFERER=1)
add_ft2_v4_case(11046191 -17 0 -60 "G4ABC JA1ABC -09" DECODIUM_WEAK_TEST_ACCEPT_MISS=1
  FT2_BENCH_MYCALL=G4ABC FT2_BENCH_PROGRESS=0)
foreach(seed IN ITEMS 11026289 11099742 11002863 11041773 11046191)
  get_test_property(test_ft2_v4_${seed} ENVIRONMENT regression_env)
  list(REMOVE_ITEM regression_env "DECODIUM_FT2_PRIMESYNC_V4=1")
  add_test(NAME test_ft2_default_${seed} COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
  set_tests_properties(test_ft2_default_${seed} PROPERTIES ENVIRONMENT "${regression_env}")
endforeach()
# The regular search emitted a phantom CQ one tone below the stronger station.
# Disable the timed retry to isolate the regular search from CPU load.
add_ft2_v4_case(11011102 -15 0 0 "K1ABC G4ABC R-11" DECODIUM_WEAK_TEST_ACCEPT_MISS=1
  FT2_BENCH_MYCALL=K1ABC FT2_BENCH_DXCALL=G4ABC FT2_BENCH_PROGRESS=2
  FT2_BENCH_INTERFERER_HZ=0 FT2_BENCH_INTERFERER_SNR=-9 FT2_BENCH_INTERFERER_PHASE_DEG=315
  FT2_BENCH_REQUIRE_INTERFERER=1 DECODIUM_FT2_COCHANNEL_MS=0)
set(ft2_cochannel_env "DECODIUM_FT2_SYNC2D=1;DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_FT2_SNR=-15;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=12;FT2_BENCH_INTERFERER_HZ=0;FT2_BENCH_INTERFERER_MS=0;FT2_BENCH_INTERFERER_SNR=-9;FT2_BENCH_INTERFERER_PHASE_DEG=135;FT2_BENCH_SEPARATE_SYNC=1;FT2_BENCH_SEED_OFFSET=9240144;FT2_BENCH_RADIUS_HZ=150;FT2_BENCH_REPEATS=1")
add_test (NAME test_ft2_cochannel_lab COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_cochannel_lab PROPERTIES ENVIRONMENT "${ft2_cochannel_env};DECODIUM_FT2_COCHANNEL_MS=0;FT2_BENCH_COCHANNEL=1")
add_test (NAME test_ft2_cochannel_timed COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
# Shift both stations to check that the retry follows the measured timestamp.
set_tests_properties (test_ft2_cochannel_timed PROPERTIES ENVIRONMENT "${ft2_cochannel_env};DECODIUM_FT2_COCHANNEL_MS=0;FT2_BENCH_COCHANNEL=2;FT2_BENCH_OFFSET_MS=-120")
add_test (NAME test_ft2_cochannel_tracking COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
string(REPLACE "INTERFERER_HZ=0" "INTERFERER_HZ=1.37" ft2_tracking_env "${ft2_cochannel_env}")
set_tests_properties (test_ft2_cochannel_tracking PROPERTIES ENVIRONMENT
  "${ft2_tracking_env};DECODIUM_FT2_COCHANNEL_MS=0;FT2_BENCH_COCHANNEL=2;FT2_BENCH_TRACK_PHASE=2;FT2_BENCH_INTERFERER_DRIFT_HZ=0.37")
add_test (NAME test_ft2_native_cochannel COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_native_cochannel PROPERTIES ENVIRONMENT
  "${ft2_tracking_env};FT2_BENCH_REQUIRE_INTERFERER=1;FT2_BENCH_INTERFERER_DRIFT_HZ=0.37")
add_test (NAME test_ft2_native_cochannel_budget COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_native_cochannel_budget PROPERTIES ENVIRONMENT
  "${ft2_tracking_env};FT2_BENCH_REQUIRE_INTERFERER=1;DECODIUM_FT2_COCHANNEL_MS=1;DECODIUM_WEAK_TEST_ACCEPT_MISS=1")
# Reproduce two false second messages observed during the paired stress run.
set(ft2_residual_env "DECODIUM_FT2_SYNC2D=1;DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_FT2_SNR=-15;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=1;FT2_BENCH_REQUIRE_INTERFERER=1;DECODIUM_WEAK_TEST_ACCEPT_MISS=1;FT2_BENCH_REPEATS=1")
add_test (NAME test_ft2_residual_aligned COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_residual_aligned PROPERTIES ENVIRONMENT
  "${ft2_residual_env};FT2_BENCH_INTERFERER_HZ=0;FT2_BENCH_INTERFERER_PHASE_DEG=90;FT2_BENCH_INTERFERER_SNR=-9;FT2_BENCH_SEED_OFFSET=8302695;FT2_BENCH_RADIUS_HZ=150")
add_test (NAME test_ft2_residual_offset COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_residual_offset PROPERTIES ENVIRONMENT
  "${ft2_residual_env};FT2_BENCH_INTERFERER_HZ=1.2;FT2_BENCH_INTERFERER_MS=-5;FT2_BENCH_INTERFERER_PHASE_DEG=45;FT2_BENCH_INTERFERER_SNR=-12;FT2_BENCH_SEED_OFFSET=8309933;FT2_BENCH_RADIUS_HZ=1300")
# Leave DECODIUM_FT2_PRIMESYNC unset to exercise the application default.
# A stronger signal 12 Hz away starts 96 ms later than the tuned station.
foreach (radius IN ITEMS 150 1300)
  add_test (NAME test_ft2_native_overlap_${radius} COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
  set_tests_properties (test_ft2_native_overlap_${radius} PROPERTIES ENVIRONMENT
    "DECODIUM_FT2_SYNC2D=1;DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_FT2_SNR=-15;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=4;FT2_BENCH_INTERFERER_HZ=12;FT2_BENCH_INTERFERER_MS=96;FT2_BENCH_INTERFERER_SNR=-12;FT2_BENCH_SEED_OFFSET=341004;FT2_BENCH_RADIUS_HZ=${radius};FT2_BENCH_REPEATS=1")
endforeach ()
add_test (NAME test_ft2_primesync_noise COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_primesync_noise PROPERTIES ENVIRONMENT
  "DECODIUM_FT2_PRIMESYNC=1;DECODIUM_FT2_SYNC2D=1;DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_FT2_SNR=-17;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=12;FT2_BENCH_NOISE_ONLY=1;FT2_BENCH_SEED_OFFSET=210000;FT2_BENCH_RADIUS_HZ=150;FT2_BENCH_REPEATS=1")
add_test (NAME test_ft2_multisymbol_drift COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_multisymbol_drift PROPERTIES ENVIRONMENT
  "DECODIUM_FT2_MULTISYMBOL=1;DECODIUM_FT2_BICM=1;DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_FT2_SNR=-13;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=8;FT2_BENCH_INTRA_DRIFT_HZ=2;FT2_BENCH_OFFSET_HZ=-1;FT2_BENCH_RADIUS_HZ=150;FT2_BENCH_REPEATS=1;DECODIUM_FT2_SYNC2D=1")
add_test (NAME test_ft2_coherent_costas COMMAND $<TARGET_FILE:test_ftx_weak_decode> --check-ft2-costas)
add_test (NAME test_ft2_bicm_mapping COMMAND $<TARGET_FILE:test_ftx_weak_decode> --check-ft2-bicm)
add_test (NAME test_ft2_bicm_noise COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_bicm_noise PROPERTIES ENVIRONMENT
  "DECODIUM_FT2_BICM=1;DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_FT2_SNR=-17;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=12;FT2_BENCH_NOISE_ONLY=1;FT2_BENCH_SEED_OFFSET=182000;FT2_BENCH_RADIUS_HZ=150;FT2_BENCH_REPEATS=1;DECODIUM_FT2_SYNC2D=1")
add_test (NAME test_ft2_adaptive_alpha_noise COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_adaptive_alpha_noise PROPERTIES ENVIRONMENT
  "DECODIUM_FT2_ADAPTIVE_ALPHA=1;DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_FT2_SNR=-17;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=12;FT2_BENCH_NOISE_ONLY=1;FT2_BENCH_SEED_OFFSET=117000;FT2_BENCH_RADIUS_HZ=150;FT2_BENCH_REPEATS=1;DECODIUM_FT2_SYNC2D=1")
add_test (NAME test_ft2_adaptive_syndrome_noise COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_adaptive_syndrome_noise PROPERTIES ENVIRONMENT
  "DECODIUM_FT2_ADAPTIVE_ALPHA=2;DECODIUM_FT2_ACCUMULO=1;DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_FT2_SNR=-20;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=4;FT2_BENCH_NOISE_ONLY=1;FT2_BENCH_SEED_OFFSET=1457000;FT2_BENCH_RADIUS_HZ=150;FT2_BENCH_REPEATS=8;DECODIUM_FT2_SYNC2D=1")
add_test (NAME test_ft2_narrow_offset COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_narrow_offset PROPERTIES ENVIRONMENT
  "DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_FT2_SNR=-12;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=6;FT2_BENCH_OFFSET_MS=-37;FT2_BENCH_OFFSET_HZ=5;FT2_BENCH_RADIUS_HZ=150;FT2_BENCH_REPEATS=1;DECODIUM_FT2_SYNC2D=1")
set_tests_properties (test_ft2_narrow_noise PROPERTIES ENVIRONMENT
  "DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_FT2_SNR=-17;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=12;FT2_BENCH_NOISE_ONLY=1;FT2_BENCH_SEED_OFFSET=94000;FT2_BENCH_RADIUS_HZ=150;FT2_BENCH_REPEATS=1;DECODIUM_FT2_SYNC2D=1")
add_test (NAME test_ft2_no_stale_cq COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft2_no_stale_cq PROPERTIES ENVIRONMENT
  "DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_MESSAGE=CQ K1ABC FN42;DECODIUM_WEAK_TEST_FT2_SNR=-18;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=1;FT2_BENCH_SEED_OFFSET=50014;FT2_BENCH_SEED_STRIDE=20;FT2_BENCH_REPEATS=8;FT2_BENCH_TRANSITION=1;DECODIUM_FT2_ACCUMULO=1;DECODIUM_FT2_SYNC2D=1")
set_tests_properties (test_ft2_independent_trials PROPERTIES ENVIRONMENT
  "DECODIUM_WEAK_TEST_MODE=FT2;DECODIUM_WEAK_TEST_FT2_SNR=-12;DECODIUM_WEAK_TEST_BENCH=1;DECODIUM_WEAK_TEST_TRIALS=4;DECODIUM_FT2_AP_MSG=1;FT2_BENCH_RADIUS_HZ=150;FT2_BENCH_REPEATS=1;DECODIUM_FT2_SYNC2D=1")
set_tests_properties (test_ftx_weak_decode PROPERTIES ENVIRONMENT "DECODIUM_WEAK_TEST_SNR=-15;DECODIUM_WEAK_TEST_FT2_SNR=-14")
add_test (NAME test_ft8_bicm_generic_fallback COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft8_bicm_generic_fallback PROPERTIES
  ENVIRONMENT "DECODIUM_WEAK_TEST_MODE=FT8;DECODIUM_WEAK_TEST_SNR=-15;DECODIUM_WEAK_TEST_TRIALS=1;DECODIUM_FT8_BICM=1;DECODIUM_FT2_DISABLE_SUPERLDPC=1")
add_test (NAME test_ft8_bicm_runtime_dispatch COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft8_bicm_runtime_dispatch PROPERTIES
  ENVIRONMENT "DECODIUM_WEAK_TEST_MODE=FT8;DECODIUM_WEAK_TEST_SNR=-15;DECODIUM_WEAK_TEST_TRIALS=1;DECODIUM_FT8_BICM=1;DECODIUM_FT2_DISABLE_SUPERLDPC=0")
add_test (NAME test_ft8_no_stale_cq COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft8_no_stale_cq PROPERTIES ENVIRONMENT
  "DECODIUM_WEAK_TEST_MODE=FT8;DECODIUM_FT8_TEST_NO_STALE_CQ=1;DECODIUM_WEAK_TEST_TRIALS=8")
add_test (NAME test_ft8_weak_decode_deep COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft8_weak_decode_deep PROPERTIES
  ENVIRONMENT "DECODIUM_WEAK_TEST_MODE=FT8;DECODIUM_WEAK_TEST_SNR=-26;DECODIUM_WEAK_TEST_TRIALS=1")
add_test (NAME test_ft8_blind_deep COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft8_blind_deep PROPERTIES ENVIRONMENT
  "DECODIUM_WEAK_TEST_MODE=FT8;DECODIUM_WEAK_TEST_SNR=-23;DECODIUM_WEAK_TEST_TRIALS=6;DECODIUM_FT8_TEST_BLIND=1;DECODIUM_FT8_JOINT=1")
add_test (NAME test_ft8_noise_only COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft8_noise_only PROPERTIES ENVIRONMENT
  "DECODIUM_WEAK_TEST_MODE=FT8;DECODIUM_FT8_TEST_NOISE_ONLY=1;DECODIUM_WEAK_TEST_TRIALS=6;DECODIUM_FT8_JOINT=1")
add_test (NAME test_ft8_hinted_decode_very_deep COMMAND $<TARGET_FILE:test_ftx_weak_decode>)
set_tests_properties (test_ft8_hinted_decode_very_deep PROPERTIES
  ENVIRONMENT "DECODIUM_WEAK_TEST_MODE=FT8;DECODIUM_WEAK_TEST_SNR=-27;DECODIUM_WEAK_TEST_TRIALS=1;DECODIUM_WEAK_TEST_ACCEPT_MISS=1"
  LABELS "accepted-limit")

add_executable (test_ft2_qso_sim test_ft2_qso_sim.cpp)
add_executable (ft2_thread_lifetime_probe tools/ft2_thread_lifetime_probe.cpp)
target_link_libraries (ft2_thread_lifetime_probe wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_executable (ft2_accumulation_lifetime_probe tools/ft2_accumulation_lifetime_probe.cpp)
target_link_libraries (ft2_accumulation_lifetime_probe wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
target_link_libraries (test_ft2_qso_sim wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_test (NAME test_ft2_qso_sim COMMAND $<TARGET_FILE:test_ft2_qso_sim>)

# Giro completo per un nominativo NON STANDARD che chiama: encode -> trama FT2
# -> decoder di produzione -> regole vere di riconoscimento. Nasce dai due
# difetti dell 11-12/9/2026 (riga invisibile, poi contatto che non si chiudeva).
add_executable (test_nonstandard_call_directed
  test_nonstandard_call_directed.cpp
  ../Sequencer/MessageTokenRules.cpp
  ../src/radio/Radio.cpp)
target_compile_definitions (test_nonstandard_call_directed PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_nonstandard_call_directed wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
add_test (NAME test_nonstandard_call_directed COMMAND $<TARGET_FILE:test_nonstandard_call_directed>)

# Saturating integer truncation of the FT2 legacy noise estimate. The helpers
# are file-local, so the test includes Detector/FtxBitmetrics.cpp itself.
add_executable (test_ft2_bitmetrics_overflow test_ft2_bitmetrics_overflow.cpp)
set_target_properties (test_ft2_bitmetrics_overflow PROPERTIES
  CXX_STANDARD 17
  CXX_STANDARD_REQUIRED ON)
target_include_directories (test_ft2_bitmetrics_overflow PRIVATE ${FFTW3_INCLUDE_DIRS})
target_link_libraries (test_ft2_bitmetrics_overflow PRIVATE ${FFTW3_LIBRARIES} ${LIBM_LIBRARIES})
add_test (NAME test_ft2_bitmetrics_overflow COMMAND $<TARGET_FILE:test_ft2_bitmetrics_overflow>)

if (DECODIUM_SUPERLDPC_ARM64_TARGET)
  add_executable (test_superldpc_neon test_superldpc_neon.cpp)
  set_target_properties (test_superldpc_neon PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON)
  add_test (NAME test_superldpc_neon COMMAND $<TARGET_FILE:test_superldpc_neon>)
endif ()

if (DECODIUM_SUPERLDPC_ARM64_TARGET OR DECODIUM_SUPERLDPC_X86_TARGET)
  add_executable (test_superldpc_dispatch
    test_superldpc_dispatch.cpp
    ../Detector/superldpc/decodium_dispatch.cpp)
  set_target_properties (test_superldpc_dispatch PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON)
  if (DECODIUM_SUPERLDPC_ARM64_TARGET)
    target_compile_definitions (test_superldpc_dispatch
      PRIVATE DECODIUM_SUPERLDPC_NEON_BUILT=1)
  else ()
    target_compile_definitions (test_superldpc_dispatch
      PRIVATE DECODIUM_SUPERLDPC_AVX2_BUILT=1 DECODIUM_SUPERLDPC_SSE2_BUILT=1)
  endif ()
  add_test (NAME test_superldpc_dispatch
    COMMAND $<TARGET_FILE:test_superldpc_dispatch>)

  # Backend stubs emulate x86 CPU/OS combinations safely, including on ARM CI.
  add_executable (test_superldpc_cpu_fallback
    test_superldpc_dispatch.cpp
    ../Detector/superldpc/decodium_dispatch.cpp)
  set_target_properties (test_superldpc_cpu_fallback PROPERTIES
    CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
  # Emulated x86 tiers: AVX2/FMA, SSE2 (the CPUs without AVX2 or YMM state)
  # and the original decoder; max-* exercise DECODIUM_SUPERLDPC_MAX_TIER.
  target_compile_definitions (test_superldpc_cpu_fallback PRIVATE
    DECODIUM_SUPERLDPC_TESTING=1 DECODIUM_SUPERLDPC_AVX2_BUILT=1
    DECODIUM_SUPERLDPC_SSE2_BUILT=1)
  foreach (cpu_case environment ui-disabled ivybridge no-avx no-avx2 no-fma no-osxsave no-ymm-state supported
                    no-sse2 max-sse2 max-generic)
    add_test (NAME test_superldpc_cpu_${cpu_case}
      COMMAND $<TARGET_FILE:test_superldpc_cpu_fallback> ${cpu_case})
  endforeach ()

  add_executable (test_ft2_legacy_cpu
    test_ft2_legacy_cpu.cpp
    ../Detector/superldpc/decodium_dispatch.cpp)
  # Ivy Bridge CPUID: on x86 builds the real FT2 decoder now runs the SSE2
  # superldpc backend from wsjt_qt with LDPC on, the original decoder with it off.
  target_compile_definitions (test_ft2_legacy_cpu PRIVATE
    DECODIUM_SUPERLDPC_TESTING=1 DECODIUM_SUPERLDPC_AVX2_BUILT=1)
  if (DECODIUM_SUPERLDPC_X86_TARGET)
    target_compile_definitions (test_ft2_legacy_cpu PRIVATE DECODIUM_SUPERLDPC_SSE2_BUILT=1)
  endif ()
  target_link_libraries (test_ft2_legacy_cpu wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
  if (MINGW)
    target_link_options (test_ft2_legacy_cpu PRIVATE -Wl,--stack,67108864)
  endif ()
  add_test (NAME test_ft2_legacy_cpu COMMAND $<TARGET_FILE:test_ft2_legacy_cpu>)
  set_tests_properties (test_ft2_legacy_cpu PROPERTIES TIMEOUT 45)
endif ()

# The AVX2/FMA and SSE2 superldpc backends (same source, two builds) must give
# identical results word for word. Uses the backends compiled into wsjt_qt;
# on a CPU without AVX2/FMA it runs only the SSE2 backend.
if (DECODIUM_SUPERLDPC_X86_TARGET AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  add_executable (test_superldpc_tiers test_superldpc_tiers.cpp)
  set_target_properties (test_superldpc_tiers PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
  target_compile_definitions (test_superldpc_tiers PRIVATE SUPERLDPC_TIERS_LINK_APP=1)
  target_link_libraries (test_superldpc_tiers wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)
  if (MINGW)
    target_link_options (test_superldpc_tiers PRIVATE -Wl,--stack,67108864)
  endif ()
  add_test (NAME test_superldpc_tiers COMMAND $<TARGET_FILE:test_superldpc_tiers> words=1200)
  set_tests_properties (test_superldpc_tiers PROPERTIES TIMEOUT 120)
endif ()

add_executable (test_secure_settings test_secure_settings.cpp)
target_sources (test_secure_settings PRIVATE ../src/security/CoordinatedSecretBackend.cpp)
target_link_libraries (test_secure_settings wsjt_qt wsjt_cxx Qt6::Test)
add_test (NAME test_secure_settings COMMAND $<TARGET_FILE:test_secure_settings>)

add_executable (test_callsign_intelligence
  test_callsign_intelligence.cpp
  ../src/services/CallsignIntelligenceService.cpp
  ../src/services/CallsignClubLogUpload.cpp
  ../src/services/CallsignIntelligenceService.h
  ../src/services/DxccLookup.cpp
  ../src/services/DxccLookup.h
  ../src/security/SecureSettings.cpp)
target_link_libraries (test_callsign_intelligence Qt6::Test Qt6::Core Qt6::Network Qt6::Sql Qt6::Gui)
if (APPLE)
  target_link_libraries (test_callsign_intelligence "-framework Security")
endif ()
if (WIN32)
  target_link_libraries (test_callsign_intelligence crypt32)
endif ()
add_test (NAME test_callsign_intelligence COMMAND $<TARGET_FILE:test_callsign_intelligence>)

add_executable (test_dxcc_lookup
  test_dxcc_lookup.cpp
  ../src/services/DxccLookup.cpp
  ../src/services/DxccLookup.h)
target_link_libraries (test_dxcc_lookup Qt6::Test Qt6::Core)
add_test (NAME test_dxcc_lookup COMMAND $<TARGET_FILE:test_dxcc_lookup>)

add_executable (test_filedownload test_filedownload.cpp)
# wsjt_cxx (Detector/FtxFst4Ldpc.cpp) calls gen_fst4wave_, which lives in
# wsjt_qt (Modulator/FtxWaveformGenerator.cpp). With a single left-to-right
# pass over the two archives that reference stays unresolved in unoptimised
# builds, so scan them as a group like link_wsjtx_cycle_group() does.
if (APPLE)
  target_link_libraries (test_filedownload wsjt_qt wsjt_cxx Qt6::Test)
else ()
  target_link_libraries (test_filedownload
    "-Wl,--start-group" wsjt_qt wsjt_cxx "-Wl,--end-group" Qt6::Test)
endif ()
add_test (NAME test_filedownload COMMAND $<TARGET_FILE:test_filedownload>)

# 1.0.234 Sprint 3 / Phase 2 performance roadmap:
# Test header-only per StreamingListModel<T> in lib/ui/. Nessuna dipendenza
# da wsjt_qt / wsjt_cxx -- solo Qt6::Test + Qt6::Concurrent (QtConcurrent::run
# per il caso thread-safety). include_directories aggiunge ${CMAKE_SOURCE_DIR}
# alla riga 19, quindi #include "lib/ui/StreamingListModel.h" risolve.
find_package (Qt6 COMPONENTS Concurrent REQUIRED)
add_executable (test_streaming_list_model test_streaming_list_model.cpp)
target_link_libraries (test_streaming_list_model Qt6::Test Qt6::Concurrent)
add_test (NAME test_streaming_list_model COMMAND $<TARGET_FILE:test_streaming_list_model>)

add_executable (test_decode_list_model
  test_decode_list_model.cpp
  ../src/models/DecodeListModel.cpp)
target_link_libraries (test_decode_list_model Qt6::Test Qt6::Core)
add_test (NAME test_decode_list_model COMMAND $<TARGET_FILE:test_decode_list_model>)

add_executable (test_decode_geometry
  test_decode_geometry.cpp
  ../Sequencer/MessageTokenRules.cpp
  ../src/core/helper_functions.cpp
  ../src/radio/Radio.cpp)
set_target_properties (test_decode_geometry PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
target_link_libraries (test_decode_geometry Qt6::Test Qt6::Core)
add_test (NAME test_decode_geometry COMMAND $<TARGET_FILE:test_decode_geometry>)

add_executable (test_decode_sequence_counter
  test_decode_sequence_counter.cpp
  ../src/models/DecodeSequenceCounter.cpp
  ../src/models/DecodeListModel.cpp
  ../src/bridge/DecodeChronology.cpp
  ../src/bridge/DecodeUtcTime.cpp
  ../src/bridge/DecodeMessageNormalization.cpp)
target_compile_options (test_decode_sequence_counter PRIVATE
  $<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-Wno-error=deprecated-declarations>)
target_link_libraries (test_decode_sequence_counter Qt6::Test Qt6::Core)
add_test (NAME test_decode_sequence_counter COMMAND $<TARGET_FILE:test_decode_sequence_counter>)

add_executable (test_decode_list_reset_qml
  test_decode_list_reset_qml.cpp ../src/models/DecodeListModel.cpp)
target_link_libraries (test_decode_list_reset_qml Qt6::Test Qt6::Quick Qt6::Qml)
target_compile_definitions (test_decode_list_reset_qml PRIVATE DECODIUM_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test (NAME test_decode_list_reset_qml COMMAND $<TARGET_FILE:test_decode_list_reset_qml>)
set_tests_properties (test_decode_list_reset_qml PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software")

add_executable (test_ft_decode_thread_budget test_ft_decode_thread_budget.cpp)
target_link_libraries (test_ft_decode_thread_budget Qt6::Test Qt6::Core)
add_test (NAME test_ft_decode_thread_budget COMMAND $<TARGET_FILE:test_ft_decode_thread_budget>)

add_executable (test_legacy_decode_window test_legacy_decode_window.cpp)
target_link_libraries (test_legacy_decode_window Qt6::Test Qt6::Core)
add_test (NAME test_legacy_decode_window COMMAND $<TARGET_FILE:test_legacy_decode_window>)

add_executable (test_b4_worked_before test_b4_worked_before.cpp)
target_compile_definitions (test_b4_worked_before PRIVATE DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_link_libraries (test_b4_worked_before Qt6::Test Qt6::Core)
add_test (NAME test_b4_worked_before COMMAND $<TARGET_FILE:test_b4_worked_before>)

add_executable (test_ft2link test_ft2link.cpp)
target_link_libraries (test_ft2link ft2link_core Qt6::Test)
add_test (NAME test_ft2link COMMAND $<TARGET_FILE:test_ft2link>)

foreach (port_test IN ITEMS burst_open_retry ack_audio_bandwidth ack_timing burst_outbound
    burst_negotiation burst_qam weak_stream_acquisition weak_audio_stream weak_stream_inbox
    weak_stream_latency fast_stream_acquisition high_audio_stream high_group_stream burst_tx_pcm)
  add_executable (test_ft2link_${port_test}
    ../tools/ft2link_weak_lab/${port_test}_port_test.cpp)
  target_link_libraries (test_ft2link_${port_test} PRIVATE ft2link_core)
  target_include_directories (test_ft2link_${port_test} PRIVATE ${PROJECT_SOURCE_DIR})
  if (MSVC)
    target_compile_options (test_ft2link_${port_test} PRIVATE /UNDEBUG)
  else ()
    target_compile_options (test_ft2link_${port_test} PRIVATE -UNDEBUG)
  endif ()
  add_test (NAME test_ft2link_${port_test}
    COMMAND $<TARGET_FILE:test_ft2link_${port_test}>)
endforeach ()

add_executable (test_ft2link_high_stream_regression ../tools/ft2link_weak_lab/high_stream_regression.cpp)
target_link_libraries (test_ft2link_high_stream_regression PRIVATE ft2link_core)
add_test (NAME test_ft2link_high_stream_regression COMMAND $<TARGET_FILE:test_ft2link_high_stream_regression>)

# Explicit hardware-dependent loopback probe; never run it as part of CTest.
if (APPLE)
  add_executable (test_ft2link_virtual_audio test_ft2link_virtual_audio.cpp)
  target_include_directories (test_ft2link_virtual_audio PRIVATE ${PROJECT_SOURCE_DIR})
  target_link_libraries (test_ft2link_virtual_audio PRIVATE ft2link_core Qt6::Core Qt6::Multimedia)
endif ()

add_executable (test_ft2link_satellite_half_duplex
  test_ft2link_satellite_half_duplex.cpp)
target_link_libraries (test_ft2link_satellite_half_duplex Qt6::Test Qt6::Core)
add_test (NAME test_ft2link_satellite_half_duplex
  COMMAND $<TARGET_FILE:test_ft2link_satellite_half_duplex>)

add_executable (test_linux_drm_gpu_usage test_linux_drm_gpu_usage.cpp)
target_link_libraries (test_linux_drm_gpu_usage Qt6::Test Qt6::Core)
add_test (NAME test_linux_drm_gpu_usage COMMAND $<TARGET_FILE:test_linux_drm_gpu_usage>)

add_executable (test_rtlsdr_dsp
  test_rtlsdr_dsp.cpp
  ../src/rtl/RtlSdrDsp.cpp
  ../src/rtl/RtlSdrDsp.h)
target_link_libraries (test_rtlsdr_dsp Qt6::Test Qt6::Core)
add_test (NAME test_rtlsdr_dsp COMMAND $<TARGET_FILE:test_rtlsdr_dsp>)

add_executable (test_rtlsdr_rf_spectrum
  test_rtlsdr_rf_spectrum.cpp
  ../src/rtl/RtlSdrRfSpectrum.cpp
  ../src/rtl/RtlSdrRfSpectrum.h)
target_link_libraries (test_rtlsdr_rf_spectrum Qt6::Test Qt6::Core)
add_test (NAME test_rtlsdr_rf_spectrum COMMAND $<TARGET_FILE:test_rtlsdr_rf_spectrum>)

add_executable (test_rtlsdr_capabilities
  test_rtlsdr_capabilities.cpp
  ../src/rtl/RtlSdrCapabilities.h)
target_link_libraries (test_rtlsdr_capabilities Qt6::Test Qt6::Core)
add_test (NAME test_rtlsdr_capabilities COMMAND $<TARGET_FILE:test_rtlsdr_capabilities>)

add_executable (test_rtlsdr_tuning_plan
  test_rtlsdr_tuning_plan.cpp
  ../src/rtl/RtlSdrTuningPlan.h)
target_link_libraries (test_rtlsdr_tuning_plan Qt6::Test Qt6::Core)
add_test (NAME test_rtlsdr_tuning_plan COMMAND $<TARGET_FILE:test_rtlsdr_tuning_plan>)

# Intentionally not registered with CTest: it opens a real USB radio.  Run it
# explicitly with DECODIUM_RTLSDR_HARDWARE_TEST=1 on a host with an RTL-SDR.
if (DECODIUM_HAS_RTLSDR)
  add_executable (test_rtlsdr_input
    test_rtlsdr_input.cpp
    ../src/rtl/RtlSdrInput.cpp
    ../src/rtl/RtlSdrInput.h
    ../src/rtl/RtlSdrDsp.cpp
    ../src/rtl/RtlSdrDsp.h)
  target_compile_definitions (test_rtlsdr_input PRIVATE DECODIUM_HAS_RTLSDR=1)
  target_link_libraries (test_rtlsdr_input Qt6::Test Qt6::Core RtlSdr::RtlSdr)
endif ()

add_executable (test_ft2link_qml_adapter
  test_ft2link_qml_adapter.cpp
  ../controllers/FT2LinkQmlAdapter.cpp
  ../controllers/FT2LinkQmlAdapter.hpp)
target_link_libraries (test_ft2link_qml_adapter ft2link_core Qt6::Test Qt6::Core Qt6::Concurrent Qt6::Multimedia)
target_compile_definitions (test_ft2link_qml_adapter
  PRIVATE
    DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    DECODIUM_FT2LINK_QML_ADAPTER_STANDALONE=1)
add_test (NAME test_ft2link_qml_adapter COMMAND $<TARGET_FILE:test_ft2link_qml_adapter>)
# The CI runners have no display: the default xcb plugin aborts at start-up.
set_tests_properties (test_ft2link_qml_adapter PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable (ft2link_bench EXCLUDE_FROM_ALL ft2link_bench.cpp)
target_link_libraries (ft2link_bench PRIVATE ft2link_core)

add_executable (ft2link_rflab_corpus
  ft2link_rflab_corpus.cpp
  ../controllers/FT2LinkQmlAdapter.cpp
  ../controllers/FT2LinkQmlAdapter.hpp)
target_link_libraries (ft2link_rflab_corpus ft2link_core Qt6::Core)
target_compile_definitions (ft2link_rflab_corpus
  PRIVATE
    DECODIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
    DECODIUM_FT2LINK_QML_ADAPTER_STANDALONE=1)

if (WSJT_BUILD_UTILS)
  # CLI smoke tests for utility binaries that are built in the main project.
  foreach(_utility_usage_target IN ITEMS
      test_q65 test_snr testEchoCall encode77 hash22calc msk144code msk144sim
      fst4sim ldpcsim240_101 ldpcsim240_74 sfoxsim sfrx sftx)
    if(TARGET ${_utility_usage_target})
      set(_usage_regex "Usage:")
      if(_utility_usage_target STREQUAL "hash22calc")
        set(_usage_regex "Usage:|Given a valid callsign")
      endif()
      add_test (NAME ${_utility_usage_target}_usage COMMAND $<TARGET_FILE:${_utility_usage_target}>)
      set_tests_properties (${_utility_usage_target}_usage PROPERTIES PASS_REGULAR_EXPRESSION "${_usage_regex}")
    endif()
  endforeach()
endif ()

# Native SSTV CI selects this target before running ``ctest -LE sstv``.  The
# ordinary tests otherwise exist only as individual executable targets, so a
# label-excluded CTest invocation can silently turn into a collection of
# "Not Run" entries when the build step materialises SSTV tests only.  Keep
# hardware-only ``test_rtlsdr_input`` out: it is intentionally not registered
# with CTest and needs a real USB receiver.
add_custom_target (decodium_regression_test_binaries)
set (_decodium_regression_test_targets
  test_qt_helpers
  test_panadapter_gpu_recovery
  test_graphics_pipeline_cache
  test_linux_graphics_safety
  test_audio_mode_change_capture_policy
  test_ssb_window_focus
  test_hamlib_release_contract
  test_cat_configuration_snapshot
  test_cat_serial_open_safety
  test_transceiver_base_split
  test_qso_sequencer_rules
  test_repeated_pcm_guard
  test_ft8_auto_tx_decode_gate
  test_tx_pipeline
  test_ptt_transition_policy
  test_net_rig_ptt_monitor
  test_mam_tx_payload_policy
  test_fox_elastic_cycle
  test_fox_power_budget
  test_audio_sink_tx_gate
  test_rtty_rx_recovery
  test_rtty_rig_mode_state
  test_auto_cq_call_policy
  test_caller_scoring
  test_native_decode_secondary_work
  test_adif_udp_payload
  test_amplifier_telemetry
  test_station_telemetry_codec
  test_qmx_telemetry
  test_decodium_update_support
  test_jt4_roundtrip
  test_dx_cluster_band
  test_decolog_cluster_link
  test_map_layer_service
  test_sgp4
  test_rotator_service
  test_cat4om_manager
  test_cat_native_migration
  test_decoport_rig_driver_thread
  test_decolink_link
  test_udp_client_id
  test_ftx_weak_decode
  test_ft8_coherent
  test_ft8_desk_pool
  test_q65_doppler
  test_q65_decoder_continuity
  test_ft2_qso_sim
  test_secure_settings
  test_callsign_intelligence
  test_dxcc_lookup
  test_filedownload
  test_streaming_list_model
  test_decode_list_model
  test_decode_geometry
  test_decode_sequence_counter
  test_decode_list_reset_qml
  test_ft_decode_thread_budget
  test_legacy_decode_window
  test_b4_worked_before
  test_ft2link
  test_ft2link_satellite_half_duplex
  test_linux_drm_gpu_usage
  test_rtlsdr_dsp
  test_rtlsdr_rf_spectrum
  test_rtlsdr_capabilities
  test_rtlsdr_tuning_plan
  test_ft2link_qml_adapter
  test_ft2_bitmetrics_overflow
  )
if (TARGET test_superldpc_neon)
  list (APPEND _decodium_regression_test_targets test_superldpc_neon)
endif ()
if (TARGET test_superldpc_dispatch)
  list (APPEND _decodium_regression_test_targets
    test_superldpc_dispatch test_superldpc_cpu_fallback test_ft2_legacy_cpu)
endif ()
if (TARGET test_decortty_tx)
  list (APPEND _decodium_regression_test_targets test_decortty_tx)
endif ()
foreach (_decodium_regression_test_target IN LISTS
    _decodium_regression_test_targets)
  add_dependencies (decodium_regression_test_binaries
    ${_decodium_regression_test_target})
endforeach ()
unset (_decodium_regression_test_target)
unset (_decodium_regression_test_targets)

add_executable(test_multisettings_switch test_multisettings_switch.cpp)
target_include_directories(test_multisettings_switch PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(test_multisettings_switch wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Widgets)
add_test(NAME test_multisettings_switch COMMAND $<TARGET_FILE:test_multisettings_switch>)
set_tests_properties(test_multisettings_switch PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

add_executable (test_world_map_frame_cadence
  test_world_map_frame_cadence.cpp
  ../src/ui/WorldMapGpuItem.cpp ../src/ui/WorldMapGpuItem.hpp
  ../src/services/MapBaseMapService.cpp ../src/services/MapBaseMapService.h
  ../src/services/MapExternalOverlayService.cpp ../src/services/MapExternalOverlayService.h
  ../src/services/MapLayerModel.cpp ../src/services/MapLayerModel.h)
target_include_directories (test_world_map_frame_cadence PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries (test_world_map_frame_cadence PRIVATE Qt6::Test Qt6::Quick Qt6::Gui Qt6::Network Qt6::Concurrent)
set_target_properties (test_world_map_frame_cadence PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_world_map_frame_cadence COMMAND $<TARGET_FILE:test_world_map_frame_cadence>)
set_tests_properties (test_world_map_frame_cadence PROPERTIES
  ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software" TIMEOUT 45)
# This scheduling test uses the software path without QSB resources. Shader-only
# helpers in the shared renderer are intentionally unused in this target.
if (CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
  target_compile_options (test_world_map_frame_cadence PRIVATE -Wno-unused-function)
endif ()

add_executable (test_ft4_decode_cancellation test_ft4_decode_cancellation.cpp)
target_include_directories (test_ft4_decode_cancellation PRIVATE ${CMAKE_SOURCE_DIR})
if (APPLE)
  target_link_libraries (test_ft4_decode_cancellation PRIVATE wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Core)
else ()
  # The two libraries use each other: wsjt_cxx needs the FST4 wave from wsjt_qt.
  target_link_libraries (test_ft4_decode_cancellation PRIVATE
    "-Wl,--start-group" wsjt_qt wsjt_cxx wsjt_fort "-Wl,--end-group" Qt6::Test Qt6::Core)
endif ()
target_compile_definitions (test_ft4_decode_cancellation PRIVATE FT4_WAV_GENERATOR="$<TARGET_FILE:ft4_make_test_wav>")
set_target_properties (test_ft4_decode_cancellation PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_dependencies (test_ft4_decode_cancellation ft4_make_test_wav)
if (MINGW)
  target_link_options (test_ft4_decode_cancellation PRIVATE -Wl,--stack,16777216)
endif ()
add_test (NAME test_ft4_decode_cancellation COMMAND $<TARGET_FILE:test_ft4_decode_cancellation>)
set_tests_properties (test_ft4_decode_cancellation PROPERTIES TIMEOUT 60)

# The fading tracker of FT4 and FT2.
add_executable (test_ftx_short_fading test_ftx_short_fading.cpp)
target_include_directories (test_ftx_short_fading PRIVATE ${CMAKE_SOURCE_DIR} ${PROJECT_BINARY_DIR})
target_compile_options (test_ftx_short_fading PRIVATE -include wsjtx_config.h)
if (APPLE)
  target_link_libraries (test_ftx_short_fading PRIVATE wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Core)
else ()
  target_link_libraries (test_ftx_short_fading PRIVATE
    "-Wl,--start-group" wsjt_qt wsjt_cxx wsjt_fort "-Wl,--end-group" Qt6::Test Qt6::Core)
endif ()
set_target_properties (test_ftx_short_fading PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
if (MINGW)
  target_link_options (test_ftx_short_fading PRIVATE -Wl,--stack,67108864)
endif ()
add_test (NAME test_ftx_short_fading COMMAND $<TARGET_FILE:test_ftx_short_fading>)
set_tests_properties (test_ftx_short_fading PROPERTIES TIMEOUT 600)

# The same tracker in the live FT2 decoder.
add_executable (test_ft2_fading test_ft2_fading.cpp ../Detector/FT2DecodeWorker.cpp)
target_include_directories (test_ft2_fading PRIVATE ${CMAKE_SOURCE_DIR} ${PROJECT_BINARY_DIR})
target_compile_options (test_ft2_fading PRIVATE -include wsjtx_config.h)
if (APPLE)
  target_link_libraries (test_ft2_fading PRIVATE wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Core)
else ()
  target_link_libraries (test_ft2_fading PRIVATE
    "-Wl,--start-group" wsjt_qt wsjt_cxx wsjt_fort "-Wl,--end-group" Qt6::Test Qt6::Core)
endif ()
set_target_properties (test_ft2_fading PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
if (MINGW)
  target_link_options (test_ft2_fading PRIVATE -Wl,--stack,67108864)
endif ()
add_test (NAME test_ft2_fading COMMAND $<TARGET_FILE:test_ft2_fading>)
set_tests_properties (test_ft2_fading PROPERTIES TIMEOUT 600)

# The second search of a slot, alone and through the three real workers.
add_executable (test_ftx_second_search test_ftx_second_search.cpp
  ../Detector/FT2DecodeWorker.cpp
  ../Detector/FT4DecodeWorker.cpp
  ../Detector/FT8DecodeWorker.cpp
  ../Decoder/decodedtext.cpp)
target_include_directories (test_ftx_second_search PRIVATE ${CMAKE_SOURCE_DIR} ${PROJECT_BINARY_DIR})
target_compile_options (test_ftx_second_search PRIVATE -include wsjtx_config.h)
if (APPLE)
  target_link_libraries (test_ftx_second_search PRIVATE wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Core)
else ()
  target_link_libraries (test_ftx_second_search PRIVATE
    "-Wl,--start-group" wsjt_qt wsjt_cxx wsjt_fort "-Wl,--end-group" Qt6::Test Qt6::Core)
endif ()
set_target_properties (test_ftx_second_search PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
if (MINGW)
  target_link_options (test_ftx_second_search PRIVATE -Wl,--stack,67108864)
endif ()
add_test (NAME test_ftx_second_search COMMAND $<TARGET_FILE:test_ftx_second_search>)
set_tests_properties (test_ftx_second_search PROPERTIES TIMEOUT 600)

# The stations heard in the past, and what is remembered of the last minutes.
add_executable (test_ftx_station_book test_ftx_station_book.cpp)
target_include_directories (test_ftx_station_book PRIVATE ${CMAKE_SOURCE_DIR} ${PROJECT_BINARY_DIR})
target_compile_options (test_ftx_station_book PRIVATE -include wsjtx_config.h)
if (APPLE)
  target_link_libraries (test_ftx_station_book PRIVATE wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Core)
else ()
  target_link_libraries (test_ftx_station_book PRIVATE
    "-Wl,--start-group" wsjt_qt wsjt_cxx wsjt_fort "-Wl,--end-group" Qt6::Test Qt6::Core)
endif ()
set_target_properties (test_ftx_station_book PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
if (MINGW)
  target_link_options (test_ftx_station_book PRIVATE -Wl,--stack,67108864)
endif ()
add_test (NAME test_ftx_station_book COMMAND $<TARGET_FILE:test_ftx_station_book>)
set_tests_properties (test_ftx_station_book PROPERTIES TIMEOUT 600)

# The FT8 round that follows a fading signal.
add_executable (test_ft8_fading test_ft8_fading.cpp)
target_include_directories (test_ft8_fading PRIVATE ${CMAKE_SOURCE_DIR} ${PROJECT_BINARY_DIR})
target_compile_options (test_ft8_fading PRIVATE -include wsjtx_config.h)
if (APPLE)
  target_link_libraries (test_ft8_fading PRIVATE wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Core)
else ()
  target_link_libraries (test_ft8_fading PRIVATE
    "-Wl,--start-group" wsjt_qt wsjt_cxx wsjt_fort "-Wl,--end-group" Qt6::Test Qt6::Core)
endif ()
set_target_properties (test_ft8_fading PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
if (MINGW)
  target_link_options (test_ft8_fading PRIVATE -Wl,--stack,67108864)
endif ()
add_test (NAME test_ft8_fading COMMAND $<TARGET_FILE:test_ft8_fading>)
set_tests_properties (test_ft8_fading PROPERTIES TIMEOUT 600)

# The marks that the log of decodes puts after a message, as the FT8 worker reads them.
add_executable (test_ft8_log_marks test_ft8_log_marks.cpp
  ../Detector/FT8DecodeWorker.hpp
  ../Decoder/decodedtext.cpp)
target_include_directories (test_ft8_log_marks PRIVATE ${CMAKE_SOURCE_DIR} ${PROJECT_BINARY_DIR})
target_compile_options (test_ft8_log_marks PRIVATE -include wsjtx_config.h)
if (APPLE)
  target_link_libraries (test_ft8_log_marks PRIVATE wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Core)
else ()
  target_link_libraries (test_ft8_log_marks PRIVATE
    "-Wl,--start-group" wsjt_qt wsjt_cxx wsjt_fort "-Wl,--end-group" Qt6::Test Qt6::Core)
endif ()
set_target_properties (test_ft8_log_marks PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test (NAME test_ft8_log_marks COMMAND $<TARGET_FILE:test_ft8_log_marks>)

# Exercise the real queue/worker with a controlled wsprd entry point. The native
# algorithm is covered separately by frozen-signal A/B and application labs.
add_executable(test_wspr_worker_queue test_wspr_worker_queue.cpp
  ${CMAKE_SOURCE_DIR}/Detector/WSPRDecodeWorker.cpp)
target_include_directories(test_wspr_worker_queue PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(test_wspr_worker_queue PRIVATE Qt6::Test Qt6::Core)
set_target_properties(test_wspr_worker_queue PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME test_wspr_worker_queue COMMAND $<TARGET_FILE:test_wspr_worker_queue>)
set_tests_properties(test_wspr_worker_queue PROPERTIES TIMEOUT 30)

add_executable(test_lab_storage_isolation test_lab_storage_isolation.cpp
  ${CMAKE_SOURCE_DIR}/src/app/DecodiumStorageMigration.cpp)
target_include_directories(test_lab_storage_isolation PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(test_lab_storage_isolation PRIVATE Qt6::Test Qt6::Core)
set_target_properties(test_lab_storage_isolation PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME test_lab_storage_isolation COMMAND $<TARGET_FILE:test_lab_storage_isolation>)

# Count resources in the real WSPR translation unit across repeated calls.
# The short FT8 WAV exercises successful input processing, not WSPR sensitivity;
# native WSPR decode equivalence uses the separate frozen reference recording.
set(wspr_resource_sources wspr_resource_probe.c)
foreach(wspr_source IN LISTS wsprd_CSRCS)
  if(NOT wspr_source STREQUAL "lib/wsprd/wsprd.c")
    list(APPEND wspr_resource_sources "${CMAKE_SOURCE_DIR}/${wspr_source}")
  endif()
endforeach()
add_executable(test_wspr_resource_cleanup ${wspr_resource_sources})
set_target_properties(test_wspr_resource_cleanup PROPERTIES AUTOMOC OFF)
target_include_directories(test_wspr_resource_cleanup PRIVATE ${FFTW3_INCLUDE_DIRS})
target_link_libraries(test_wspr_resource_cleanup PRIVATE ${FFTW3_LIBRARIES} ${LIBM_LIBRARIES})
# Its CTest entries have other names, so name it for the CI aggregate here.
add_dependencies(decodium_regression_test_binaries test_wspr_resource_cleanup)
foreach(wspr_case IN ITEMS valid missing cancel mixed early after-read)
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/wspr-resources-${wspr_case}")
endforeach()
add_test(NAME test_wspr_resource_valid COMMAND $<TARGET_FILE:test_wspr_resource_cleanup>
  "${CMAKE_CURRENT_BINARY_DIR}/wspr-resources-valid"
  "${CMAKE_SOURCE_DIR}/tests/bridge_refactor_fixtures/ft8-k1abc-1500.wav" 0)
add_test(NAME test_wspr_resource_missing COMMAND $<TARGET_FILE:test_wspr_resource_cleanup>
  "${CMAKE_CURRENT_BINARY_DIR}/wspr-resources-missing"
  "${CMAKE_CURRENT_BINARY_DIR}/wspr-resources-missing/nonexistent.wav" 1)
add_test(NAME test_wspr_resource_cancel_restart COMMAND $<TARGET_FILE:test_wspr_resource_cleanup>
  "${CMAKE_CURRENT_BINARY_DIR}/wspr-resources-cancel"
  "${CMAKE_SOURCE_DIR}/tests/bridge_refactor_fixtures/ft8-k1abc-1500.wav" 0 cancel)
add_test(NAME test_wspr_resource_cancel_mixed_input COMMAND $<TARGET_FILE:test_wspr_resource_cleanup>
  "${CMAKE_CURRENT_BINARY_DIR}/wspr-resources-mixed"
  "${CMAKE_SOURCE_DIR}/tests/bridge_refactor_fixtures/ft8-k1abc-1500.wav" 0 mixed)
foreach(wspr_case IN ITEMS early after-read)
  add_test(NAME test_wspr_resource_cancel_${wspr_case} COMMAND $<TARGET_FILE:test_wspr_resource_cleanup>
    "${CMAKE_CURRENT_BINARY_DIR}/wspr-resources-${wspr_case}"
    "${CMAKE_SOURCE_DIR}/tests/bridge_refactor_fixtures/ft8-k1abc-1500.wav" 0 "${wspr_case}")
endforeach()
set_tests_properties(test_wspr_resource_valid test_wspr_resource_missing test_wspr_resource_cancel_restart test_wspr_resource_cancel_mixed_input test_wspr_resource_cancel_early test_wspr_resource_cancel_after-read PROPERTIES TIMEOUT 60)

# Build the maintained simulator without enabling unrelated utility targets.
add_executable(q65_performance_fixture ../utils/q65sim.cpp)
target_include_directories(q65_performance_fixture PRIVATE ${PROJECT_BINARY_DIR})
target_link_libraries(q65_performance_fixture PRIVATE wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)

# Native FST4 profiling is opt-in and does not exercise the GUI or network.
add_executable(fst4_performance_probe fst4_performance_probe.cpp)
target_include_directories(fst4_performance_probe PRIVATE ${PROJECT_BINARY_DIR})
target_link_libraries(fst4_performance_probe PRIVATE wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)

add_executable(test_fst4_decode_cancellation test_fst4_decode_cancellation.cpp)
target_include_directories(test_fst4_decode_cancellation PRIVATE ${PROJECT_BINARY_DIR})
target_link_libraries(test_fst4_decode_cancellation PRIVATE wsjt_qt wsjt_cxx wsjt_fort Qt6::Test Qt6::Core)
add_test(NAME test_fst4_decode_cancellation COMMAND test_fst4_decode_cancellation)
set_tests_properties(test_fst4_decode_cancellation PROPERTIES TIMEOUT 30)

add_executable(fst4_performance_fixture ../utils/fst4sim.cpp)
target_include_directories(fst4_performance_fixture PRIVATE ${PROJECT_BINARY_DIR})
target_link_libraries(fst4_performance_fixture PRIVATE wsjt_qt wsjt_cxx wsjt_fort Qt6::Core)

add_executable(test_appimage_qml_snapshot test_appimage_qml_snapshot.cpp)
target_include_directories(test_appimage_qml_snapshot PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(test_appimage_qml_snapshot PRIVATE Qt6::Core Qt6::Test)
add_test(NAME test_appimage_qml_snapshot COMMAND $<TARGET_FILE:test_appimage_qml_snapshot>)
set_tests_properties(test_appimage_qml_snapshot PROPERTIES TIMEOUT 30)

add_executable(test_panadapter_black_autorange test_panadapter_black_autorange.cpp)
target_include_directories(test_panadapter_black_autorange PRIVATE ${CMAKE_SOURCE_DIR})
set_target_properties(test_panadapter_black_autorange PROPERTIES CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME test_panadapter_black_autorange COMMAND test_panadapter_black_autorange)

add_executable(test_decosync_measurements test_decosync_measurements.cpp
  ../Network/DecoSyncTime.cpp ../Network/DecoSyncTime.hpp
  ../Network/DecoSyncKalman.cpp ../Network/DecoSyncKalman.hpp
  ../Network/DecoSyncSelfCal.cpp ../Network/DecoSyncSelfCal.hpp
  ../Network/HttpsTimeSource.cpp ../Network/HttpsTimeSource.hpp
  ../Network/NtpClient.cpp ../Network/NtpClient.hpp)
target_include_directories(test_decosync_measurements PRIVATE ${CMAKE_SOURCE_DIR})
target_link_libraries(test_decosync_measurements PRIVATE Qt6::Core Qt6::Network Qt6::Test)
target_compile_options(test_decosync_measurements PRIVATE -Wno-deprecated-declarations)
set_target_properties(test_decosync_measurements PROPERTIES
  AUTOMOC ON CXX_STANDARD 17 CXX_STANDARD_REQUIRED ON)
add_test(NAME test_decosync_measurements COMMAND $<TARGET_FILE:test_decosync_measurements>)
set_tests_properties(test_decosync_measurements PROPERTIES TIMEOUT 30)

decodium_slow_down_tests_under_sanitizers ()
if (CMAKE_CXX_FLAGS MATCHES "-fsanitize")
  # Its search lasts at most 100 ms by design, too short here for the weak station:
  # the code runs under the sanitizers, the decode is required in the other builds.
  set_property (TEST test_ft2_native_cochannel APPEND PROPERTY ENVIRONMENT "DECODIUM_WEAK_TEST_ACCEPT_MISS=1")
endif ()
