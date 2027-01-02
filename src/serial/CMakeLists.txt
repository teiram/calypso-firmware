add_library(serial STATIC
    SerialPort.cxx
    SerialService.cxx
    YmodemReceiver.cxx
    UploadFile.cxx
    CardTree.cxx
)

target_include_directories(serial PRIVATE
    .
    ../core
    ..
    ../mist
    ../midi
    ../tape
    ../../libs
    ../../libs/mist-firmware
)

target_link_libraries(serial
    mist
    pico_stdio_uart
    pico_stdlib
    hardware_dma
    hardware_uart
    pico_audio
    pico_audio_i2s
)
