// Written by tools/make_qr.py (re_tasm2-nx): the start menu's QR codes. Do not edit; run the script.
#pragma once
#include <cstdint>

namespace tasm {

struct QrCode {
  int size;                 // modules per side
  const char* text;
  const std::uint64_t* rows;  // one row per module line, bit x = column x (1 = dark)
};

inline constexpr std::uint64_t kQrSourceRows[29] = {
    0x000000001fc8f47full, 0x00000000105fdf41ull, 0x0000000017545e5dull, 0x000000001744465dull,
    0x00000000174dbd5dull, 0x00000000105aa441ull, 0x000000001fd5557full, 0x00000000000e3200ull,
    0x0000000009124a55ull, 0x000000001250088aull, 0x000000001d7023fcull, 0x00000000099f8a0bull,
    0x000000001a738470ull, 0x000000001273220eull, 0x000000001b444f6cull, 0x000000000a767339ull,
    0x000000001ade5e7eull, 0x0000000016614b8aull, 0x0000000019a22671ull, 0x000000000bfe9596ull,
    0x0000000001fb09d1ull, 0x000000001d1f2500ull, 0x000000001b5f447full, 0x000000001b13e641ull,
    0x0000000019f2555dull, 0x000000001d93705dull, 0x0000000013884b5dull, 0x00000000093f4641ull,
    0x0000000019b8917full,
};
inline constexpr QrCode kQrSource{29, "https://github.com/daitama/re_tasm2-nx", kQrSourceRows};

inline constexpr std::uint64_t kQrSupportRows[25] = {
    0x0000000001fd007full, 0x000000000104d841ull, 0x0000000001741b5dull, 0x000000000175b15dull,
    0x000000000175395dull, 0x000000000104ef41ull, 0x0000000001fd557full, 0x0000000000001700ull,
    0x00000000007dec7dull, 0x0000000000890887ull, 0x0000000001a3aa72ull, 0x000000000108cf02ull,
    0x0000000001d6e042ull, 0x0000000000a93713ull, 0x0000000001bfe37dull, 0x00000000011c520dull,
    0x00000000005fb0d5ull, 0x000000000031a300ull, 0x0000000001d5787full, 0x0000000000314b41ull,
    0x0000000001df8d5dull, 0x0000000001f7b75dull, 0x000000000163655dull, 0x00000000013db041ull,
    0x0000000001fad17full,
};
inline constexpr QrCode kQrSupport{25, "https://dnds.carrd.co/", kQrSupportRows};

}  // namespace tasm
