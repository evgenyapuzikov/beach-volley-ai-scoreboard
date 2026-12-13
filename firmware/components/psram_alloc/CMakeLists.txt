# psram_alloc — C++ `new` from PSRAM for the tasks that ask for it (the AI
# referee, the Bluetooth link, speech detection: JSON trees of many small
# objects), so internal RAM stays free for DMA, Wi-Fi, TLS and the BLE
# controller. Other tasks keep the default (small allocations internal).
idf_component_register(
  SRCS "src/psram_alloc.cpp"
  INCLUDE_DIRS "include"
  PRIV_REQUIRES freertos heap
  WHOLE_ARCHIVE  # the operator new replacements must win over libstdc++'s
)
target_compile_features(${COMPONENT_LIB} PRIVATE cxx_std_17)
