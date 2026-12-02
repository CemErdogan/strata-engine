#include "strata/net/rollback_report.h"

#include <cstdio>
#include <string>

#include "strata/sim/result_file.h"

namespace strata::net {
namespace {

std::string format(const char* pattern, auto... values) {
    const int length = std::snprintf(nullptr, 0, pattern, values...);
    std::string text(static_cast<std::size_t>(length) + 1, '\0');
    std::snprintf(text.data(), text.size(), pattern, values...);
    text.resize(static_cast<std::size_t>(length));
    return text;
}

unsigned long long wide(std::uint64_t value) {
    return static_cast<unsigned long long>(value);
}

std::string desync_text(const SessionResult& result) {
    if (!result.desync) {
        return "none";
    }
    return format("tick:%llu", wide(result.desync->tick));
}

std::string settings_json(const SessionSettings& settings, std::uint32_t threads) {
    return format(
        "{\"scene\":\"%s\",\"seed\":%llu,\"ticks\":%llu,\"threads\":%u,\"latency_ms\":%u,\"jitter_ms\":%u,"
        "\"loss\":%.6f,\"reorder\":%.6f,\"input_delay\":%u,\"rollback_window\":%u,\"hash_interval\":%u,"
        "\"max_inputs_per_packet\":%u,\"hash_reports_per_packet\":%u,\"snapshot_mode\":\"%s\"}",
        std::string(settings.scene->name).c_str(), wide(settings.seed), wide(settings.ticks), threads,
        settings.conditions.latency_ms, settings.conditions.jitter_ms, settings.conditions.loss,
        settings.conditions.reorder, settings.input_delay, settings.rollback_window, settings.hash_interval,
        settings.max_inputs_per_packet, settings.hash_reports_per_packet,
        settings.snapshot_mode == ecs::SnapshotMode::full ? "full" : "dirty");
}

std::string result_json(const SessionResult& result) {
    return format(
        "{\"status\":\"%s\",\"frames\":%llu,\"rollbacks\":%llu,\"resimulated_ticks\":%llu,\"mean_resimulated\":%.4f,"
        "\"max_resimulated\":%llu,\"stalls\":%llu,\"hash_checks\":%llu,\"expected_hash_checks\":%llu,\"packets_sent\":%llu,\"packets_lost\":%llu,"
        "\"packets_reordered\":%llu,\"final_hash_peer0\":\"%016llx\",\"final_hash_peer1\":\"%016llx\"}",
        std::string(session_status_name(result.status)).c_str(), wide(result.frames), wide(result.rollbacks),
        wide(result.resimulated_ticks), result.mean_resimulated(), wide(result.max_resimulated), wide(result.stalls),
        wide(result.hash_checks), wide(result.expected_hash_checks), wide(result.network.sent),
        wide(result.network.lost), wide(result.network.reordered), wide(result.final_hashes[0]), wide(result.final_hashes[1]));
}

}

std::string format_rollback_summary(const SessionSettings& settings, const SessionResult& result) {
    return format(
        "scene=%s seed=%llu ticks=%llu latency_ms=%u jitter_ms=%u loss=%.4f input_delay=%u rollback_window=%u "
        "frames=%llu rollbacks=%llu rollbacks_peer0=%llu rollbacks_peer1=%llu resimulated_ticks=%llu "
        "mean_resimulated=%.4f max_resimulated=%llu stalls=%llu packets_sent=%llu packets_lost=%llu "
        "packets_reordered=%llu hash_checks=%llu expected_hash_checks=%llu desync=%s final_tick_peer0=%llu final_tick_peer1=%llu "
        "final_hash_peer0=%016llx final_hash_peer1=%016llx verdict=%s",
        std::string(settings.scene->name).c_str(), wide(settings.seed), wide(settings.ticks),
        settings.conditions.latency_ms, settings.conditions.jitter_ms, settings.conditions.loss, settings.input_delay,
        settings.rollback_window, wide(result.frames), wide(result.rollbacks), wide(result.peers[0].rollbacks),
        wide(result.peers[1].rollbacks), wide(result.resimulated_ticks), result.mean_resimulated(),
        wide(result.max_resimulated), wide(result.stalls), wide(result.network.sent), wide(result.network.lost),
        wide(result.network.reordered), wide(result.hash_checks), wide(result.expected_hash_checks),
        desync_text(result).c_str(),
        wide(result.final_ticks[0]), wide(result.final_ticks[1]), wide(result.final_hashes[0]),
        wide(result.final_hashes[1]), std::string(session_status_name(result.status)).c_str());
}

std::string format_rollback_csv(const SessionSettings& settings, const SessionResult& result, std::uint32_t threads,
                                const std::string& info_json) {
    std::string out;
    out += "# strata-rollback-csv format=1\n";
    out += "# rollback-json: " + settings_json(settings, threads) + "\n";
    out += "# result-json: " + result_json(result) + "\n";
    out += "# info-json-begin\n";
    sim::append_commented_lines(out, info_json);
    out += "# info-json-end\n";
    out += "frame,peer,tick,confirmed_tick,remote_frontier,resimulated,rollbacks,stalled\n";
    for (const FrameSample& sample : result.samples) {
        out += format("%llu,%u,%llu,%llu,%llu,%u,%llu,%u\n", wide(sample.frame), sample.peer, wide(sample.tick),
                      wide(sample.confirmed_tick), wide(sample.remote_frontier), sample.resimulated,
                      wide(sample.rollbacks), sample.stalled ? 1U : 0U);
    }
    return out;
}

}
