#pragma once

#include <cstdint>

// Byte 0 of EFUSE_BLK_USER_DATA. Each provisioned value selects one board profile.
enum class BoardIdentity : uint8_t {
  Unprovisioned = 0x00,
  OneGen9 = 0xA5,
  OpenAir = 0x5A,
  OneGen10 = 0xA6,
};

enum class BoardStartup { Gen10, Unprovisioned, Unsupported, ReadError };

constexpr BoardStartup select_board(bool read_ok, uint8_t raw_id) {
  if (!read_ok) {
    return BoardStartup::ReadError;
  }
  switch (static_cast<BoardIdentity>(raw_id)) {
  case BoardIdentity::OneGen10:
    return BoardStartup::Gen10;
  case BoardIdentity::Unprovisioned:
    return BoardStartup::Unprovisioned;
  default:
    return BoardStartup::Unsupported;
  }
}
