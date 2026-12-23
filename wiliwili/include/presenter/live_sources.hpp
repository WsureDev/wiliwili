#pragma once

#include <algorithm>
#include <string>
#include <unordered_set>
#include <vector>
#include "bilibili/result/home_live_result.h"

struct LiveSource {
    std::string url;
    std::string format;
    std::string codec;
};

struct LiveSources {
    int current_qn = 0;
    std::vector<int> accept_qn;
    std::vector<LiveSource> routes;
};

// Keep the server's preferred route first. Fail over within the negotiated
// quality, first to another CDN, then to another container or codec.
inline LiveSources selectLiveSources(const bilibili::LivePlayUrl& play, int requested) {
    struct Candidate {
        const bilibili::LiveStreamFormatCodec* codec;
        LiveSource source;
    };
    std::vector<Candidate> candidates;
    std::unordered_set<std::string> seen;
    for (const auto& stream : play.stream) {
        for (const auto& format : stream.format) {
            for (const auto& codec : format.codec) {
                if (codec.base_url.empty()) {
                    continue;
                }
                for (const auto& info : codec.url_info) {
                    if (info.host.empty()) {
                        continue;
                    }
                    auto url = info.host + codec.base_url + info.extra;
                    if (seen.insert(url).second) {
                        candidates.push_back({&codec, {std::move(url), format.format_name, codec.codec_name}});
                    }
                }
            }
        }
    }

    if (candidates.empty()) {
        return {};
    }
    auto primary = candidates.begin();
    if (requested > 0) {
        const auto exact = std::find_if(candidates.begin(), candidates.end(), [requested](const auto& entry) {
            return entry.codec->current_qn == requested;
        });
        if (exact != candidates.end()) {
            primary = exact;
        }
    }
    const auto& selected = *primary->codec;
    LiveSources result{selected.current_qn, selected.accept_qn, {}};
    std::stable_partition(candidates.begin(), candidates.end(), [&selected](const auto& entry) {
        return entry.source.codec == selected.codec_name;
    });
    for (auto& entry : candidates) {
        if (entry.codec->current_qn == selected.current_qn) {
            result.routes.push_back(std::move(entry.source));
        }
    }
    return result;
}
