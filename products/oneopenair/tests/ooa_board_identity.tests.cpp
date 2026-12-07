/**
 * AirGradient OneOpenAir — Board identity tests
 *
 * Checks startup decisions for provisioned, blank, and unreadable identities.
 *
 * AirGradient
 * https://airgradient.com
 *
 * CC BY-SA 4.0 Attribution-ShareAlike 4.0 International License
 */

#include <catch2/catch_test_macros.hpp>

#include "board/ooa_board_identity.h"

TEST_CASE("OneOpenAir admits only a readable Gen 10 identity", "[oneopenair][board]") {
  CHECK(select_board(true, 0xA6) == BoardStartup::Gen10);
  CHECK(select_board(true, 0x00) == BoardStartup::Unprovisioned);
  CHECK(select_board(true, 0xA5) == BoardStartup::Unsupported);
  CHECK(select_board(true, 0x5A) == BoardStartup::Unsupported);
  CHECK(select_board(true, 0xFF) == BoardStartup::Unsupported);
  CHECK(select_board(false, 0xA6) == BoardStartup::ReadError);
  CHECK(select_board(false, 0x00) == BoardStartup::ReadError);
}
