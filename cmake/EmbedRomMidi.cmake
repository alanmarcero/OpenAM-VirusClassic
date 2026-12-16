# SPDX-License-Identifier: MPL-2.0
# Generates VirusClassicBundledRomData.cpp from unmodified Access Virus Classic OS 4.90 .mid files.
cmake_minimum_required(VERSION 3.22)

function(embed_file INPUT_PATH SYMBOL_NAME OUT_VAR)
    file(READ "${INPUT_PATH}" _hex HEX)
    string(LENGTH "${_hex}" _hex_len)
    math(EXPR _byte_len "${_hex_len} / 2")
    # Format as 0xNN, chunks fast using regex replace
    string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_hex}")
    set(_block "static const uint8_t ${SYMBOL_NAME}[] = {\n${_bytes}\n};\n")
    set(_block "${_block}static constexpr size_t ${SYMBOL_NAME}_size = ${_byte_len};\n")
    set(${OUT_VAR} "${_block}" PARENT_SCOPE)
endfunction()

embed_file("${FIRST_MID}" "kFirstMid" _part1)
embed_file("${SECOND_MID}" "kSecondMid" _part2)

file(WRITE "${OUT_CPP}" "/* Auto-generated from roms/first_cl_061_release.mid and roms/second_cl_1024.mid. */\n"
    "#include \"hw/VirusClassicBundledRom.h\"\n\n"
    "namespace virusclassic {\n"
    "${_part1}\n"
    "${_part2}\n"
    "const uint8_t* bundledFirstMidData() noexcept { return kFirstMid; }\n"
    "size_t bundledFirstMidSize() noexcept { return kFirstMid_size; }\n"
    "const uint8_t* bundledSecondMidData() noexcept { return kSecondMid; }\n"
    "size_t bundledSecondMidSize() noexcept { return kSecondMid_size; }\n"
    "} // namespace virusclassic\n")
