/*
 * @file IdentityGolden.hpp
 * @brief One identity file's bytes, checked by the C++ writer and the web reader alike.
 * @author Ruslan Kovtun (shpegun60). SPDX-License-Identifier: MIT
 *
 * id 0028003A3132510D33373935, name "Стенд 2", model PA-3, firmware 1.4.2,
 * as wire/IdentityWire.hpp writes it. Session.cpp checks that write() makes
 * exactly these bytes; tests/identity_web/Check.mjs reads the hex below from
 * this file and checks that web/telemetry.js decodes it to the same texts.
 */
#ifndef TELEMETRY_TESTS_DEVICE_FILES_IDENTITY_GOLDEN_HPP
#define TELEMETRY_TESTS_DEVICE_FILES_IDENTITY_GOLDEN_HPP
#pragma once

#include <string_view>

namespace identity_golden {
// identity-golden-hex-begin
inline constexpr std::string_view hex =
    "54494431010000004100040018003030323830303341333133323531304433333337333933350C00D0A1D182D0B5D0BDD0B42032040050412D330500312E342E32";
// identity-golden-hex-end
} // namespace identity_golden
#endif
