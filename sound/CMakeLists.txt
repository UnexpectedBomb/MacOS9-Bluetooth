cmake_minimum_required(VERSION 3.13)
project(BluetoothSound C)

# "Bluetooth Sound": headphones as a sound output of Mac OS 9. A Component Manager file for the
# Extensions folder. Output: build/BluetoothSound.bin
set(CMAKE_C_STANDARD 99)
add_compile_options(-O2 -fno-strict-aliasing -Wall -Wno-multichar)
set(TOP ${CMAKE_CURRENT_SOURCE_DIR}/..)

add_library(BluetoothSoundLib SHARED bt_sound.c)
set_target_properties(BluetoothSoundLib PROPERTIES
    LINK_FLAGS "-Wl,-eMainRD -Wl,-bE:${CMAKE_CURRENT_SOURCE_DIR}/bt_sound.exp"
    LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/bt_sound.exp")
target_link_libraries(BluetoothSoundLib SoundLib InterfaceLib)

add_custom_command(OUTPUT BluetoothSound.pef
    COMMAND ${MAKE_PEF} libBluetoothSoundLib.so -o BluetoothSound.pef
    DEPENDS BluetoothSoundLib)

set(RSRC ${CMAKE_CURRENT_SOURCE_DIR}/bt_sound.r ${TOP}/cpanel/bt_icon.r ${TOP}/icons/bt_icons.r)
add_custom_command(OUTPUT BluetoothSound.bin
    COMMAND ${REZ} ${REZ_FLAGS} ${RSRC} -o "Bluetooth Sound" --cc BluetoothSound-raw.bin -t "thng" -c "BTsn"
    COMMAND python3 ${TOP}/scripts/set-custom-icon.py BluetoothSound-raw.bin BluetoothSound.bin
            --name "Bluetooth Sound"
    DEPENDS BluetoothSound.pef ${RSRC} ${TOP}/scripts/set-custom-icon.py
    VERBATIM)
add_custom_target(BluetoothSound ALL DEPENDS BluetoothSound.bin)
