#pragma once

#include <string>

#include "strata/net/session_settings.h"
#include "strata/net/session_types.h"

namespace strata::net {

std::string format_rollback_summary(const SessionSettings& settings, const SessionResult& result);
std::string format_rollback_csv(const SessionSettings& settings, const SessionResult& result, std::uint32_t threads,
                                const std::string& info_json);

}
