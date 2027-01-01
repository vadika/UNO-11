set(emu "../../Emulator")
if(UNO11_WIFI)
  set(wifi_source "wifi.cpp")
endif()
idf_component_register(SRCS "main.cpp" ${wifi_source} "${emu}/board.cpp" "${emu}/cpu.cpp" "${emu}/machine.cpp"
                            "${emu}/mmu.cpp" "${emu}/unibus.cpp" "${emu}/pdp.S"
                       INCLUDE_DIRS "." "${emu}" "../../tools/xy/main")
target_compile_definitions(${COMPONENT_LIB} PRIVATE UNO11_44)
if(UNO11_WIFI)
  target_compile_definitions(${COMPONENT_LIB} PRIVATE UNO11_WIFI)
endif()
