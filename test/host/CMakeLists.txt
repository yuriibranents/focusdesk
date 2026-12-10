cmake_minimum_required(VERSION 3.16)
project(focusdesk_host_tests C)
enable_testing()

add_executable(test_smoke test_smoke.c)
add_test(NAME smoke COMMAND test_smoke)
add_executable(test_sitting_monitor
  test_sitting_monitor.c
  ../../components/sitting_monitor/sitting_monitor.c)
target_include_directories(test_sitting_monitor PRIVATE
  ../../components/focusdesk_common/include
  ../../components/sitting_monitor/include)
add_test(NAME sitting_monitor COMMAND test_sitting_monitor)


add_executable(test_fd_heartbeat
  test_fd_heartbeat.c
  ../../components/event_bus/fd_heartbeat.c)
target_include_directories(test_fd_heartbeat PRIVATE
  ../../components/focusdesk_common/include
  ../../components/event_bus/include)
add_test(NAME fd_heartbeat COMMAND test_fd_heartbeat)

add_executable(test_event_bus
  test_event_bus.c
  ../../components/event_bus/event_bus.c)
target_include_directories(test_event_bus PRIVATE
  fake
  ../../components/focusdesk_common/include
  ../../components/event_bus/include)
add_test(NAME event_bus COMMAND test_event_bus)

add_executable(test_focus_session
  test_focus_session.c
  ../../components/focus_session/focus_session.c)
target_include_directories(test_focus_session PRIVATE
  ../../components/focusdesk_common/include
  ../../components/focus_session/include)
add_test(NAME focus_session COMMAND test_focus_session)


add_executable(test_task_scheduler
  test_task_scheduler.c
  ../../components/task_scheduler/task_scheduler.c)
target_include_directories(test_task_scheduler PRIVATE
  ../../components/focusdesk_common/include
  ../../components/task_scheduler/include)
add_test(NAME task_scheduler COMMAND test_task_scheduler)

add_executable(test_arbiter
  test_arbiter.c
  ../../components/arbiter/arbiter.c)
target_include_directories(test_arbiter PRIVATE
  ../../components/focusdesk_common/include
  ../../components/arbiter/include)
add_test(NAME arbiter COMMAND test_arbiter)
add_executable(test_presence
  test_presence.c
  ../../components/presence/ld2410_parser.c
  ../../components/presence/presence_filter.c)
target_include_directories(test_presence PRIVATE
  ../../components/focusdesk_common/include
  ../../components/presence/include)
add_test(NAME presence COMMAND test_presence)
add_executable(test_storage
  test_storage.c
  ../../components/storage/state_codec.c
  ../../components/storage/state_saver.c
  ../../components/sitting_monitor/sitting_monitor.c
  ../../components/focus_session/focus_session.c
  ../../components/task_scheduler/task_scheduler.c)
target_include_directories(test_storage PRIVATE
  ../../components/focusdesk_common/include
  ../../components/storage/include
  ../../components/sitting_monitor/include
  ../../components/focus_session/include
  ../../components/task_scheduler/include)
add_test(NAME storage COMMAND test_storage)
add_executable(test_event_generator
  test_event_generator.c
  ../../components/event_generator/event_generator.c)
target_include_directories(test_event_generator PRIVATE
  ../../components/focusdesk_common/include
  ../../components/event_generator/include)
add_test(NAME event_generator COMMAND test_event_generator)

add_executable(replay
  replay.c
  ../../components/event_generator/event_generator.c
  ../../components/sitting_monitor/sitting_monitor.c
  ../../components/focus_session/focus_session.c
  ../../components/task_scheduler/task_scheduler.c
  ../../components/arbiter/arbiter.c)
target_include_directories(replay PRIVATE
  ../../components/focusdesk_common/include
  ../../components/event_generator/include
  ../../components/sitting_monitor/include
  ../../components/focus_session/include
  ../../components/task_scheduler/include
  ../../components/arbiter/include)
foreach(sc sitting_break focus_session task_during_break return_after_break
           session_and_task break_at_session_end)
  add_test(NAME scenario_${sc}
    COMMAND replay ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${sc}.txt
            --check ${CMAKE_CURRENT_SOURCE_DIR}/scenarios/${sc}.expected)
endforeach()

add_executable(test_ui_core
  test_ui_core.c
  ../../components/screens/screens.c
  ../../components/screens/display_text.c
  ../../components/ui/ui_core.c
  ../../components/ui/ui_hw_log.c)
target_include_directories(test_ui_core PRIVATE
  ../../components/focusdesk_common/include
  ../../components/screens/include
  ../../components/ui/include)
add_test(NAME ui_core COMMAND test_ui_core)

add_executable(ui_demo
  ui_demo.c
  ../../components/screens/screens.c
  ../../components/screens/display_text.c
  ../../components/ui/ui_core.c
  ../../components/ui/ui_hw_log.c
  ../../components/focus_session/focus_session.c
  ../../components/task_scheduler/task_scheduler.c
  ../../components/arbiter/arbiter.c)
target_include_directories(ui_demo PRIVATE
  ../../components/focusdesk_common/include
  ../../components/screens/include
  ../../components/ui/include
  ../../components/focus_session/include
  ../../components/task_scheduler/include
  ../../components/arbiter/include)
add_test(NAME ui_demo
  COMMAND ui_demo --check ${CMAKE_CURRENT_SOURCE_DIR}/ui_screens.expected)

# C7: MQTT JSON protocol tests
set(CJSON_DIR
    "$ENV{IDF_PATH}/components/json/cJSON"
    CACHE PATH "Path to cJSON sources")

if(EXISTS "${CJSON_DIR}/cJSON.c" AND
   EXISTS "${CJSON_DIR}/cJSON.h")

  add_executable(test_sync_protocol
    test_sync_protocol.c
    ../../components/sync/sync_protocol.c
    "${CJSON_DIR}/cJSON.c")

  target_include_directories(test_sync_protocol PRIVATE
    ../../components/focusdesk_common/include
    ../../components/sync/include
    "${CJSON_DIR}")

  if(UNIX)
    target_link_libraries(test_sync_protocol PRIVATE m)
  endif()

  add_test(NAME sync_protocol COMMAND test_sync_protocol)

else()
  message(WARNING
    "cJSON not found: sync_protocol tests disabled")
endif()

add_executable(test_input_decode
  test_input_decode.c
  ../../components/input/input_decode.c
  ../../components/buzzer/buzzer_patterns.c)
target_include_directories(test_input_decode PRIVATE
  fake
  ../../components/focusdesk_common/include
  ../../components/input/include
  ../../components/buzzer/include)
add_test(NAME input_decode COMMAND test_input_decode)

add_executable(test_task_ui_integration
  test_task_ui_integration.c
  ../../components/arbiter/arbiter.c
  ../../components/task_scheduler/task_scheduler.c
  ../../components/ui/ui_core.c
  ../../components/screens/screens.c
  ../../components/screens/display_text.c)

target_include_directories(test_task_ui_integration PRIVATE
  ../../components/focusdesk_common/include
  ../../components/arbiter/include
  ../../components/task_scheduler/include
  ../../components/ui/include
  ../../components/screens/include)

add_test(NAME task_ui_integration
  COMMAND test_task_ui_integration)