#include <cassert>
#include <iostream>
#include "domain/content_filter.hpp"
#include "bilibili/result/home_result.h"
#include "presenter/live_sources.hpp"

using namespace bilibili;
using namespace wiliwili::filter;
using nlohmann::json;

static void recommendations() {
    const auto rows = json::parse(R"({"item":[
        {"owner":{"mid":4294967297}},
        {"business_info":null},
        {"business_info":{}},
        {"business_info":{"is_ad":true}},
        {"business_info":{"archive":{"aid":11}}},
        {"business_info":{"adver_name":"Sponsor"}}
    ]})").get<RecommendVideoListResultWrapper>().item;
    assert(rows.size() == 6);
    for (size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        assert(row.isPromotion() == (i >= 3));
        assert(showRecommendation(true, row.isPromotion(), row.owner.mid, {}) == (i < 3));
        assert(showRecommendation(false, row.isPromotion(), row.owner.mid, {}));
    }
    assert(!showRecommendation(false, false, rows[0].owner.mid, {4294967297ULL}));
    assert(showRecommendation(true, false, rows[0].owner.mid, {1}));
}

static void liveAreas() {
    const auto catalog = json::parse(R"({"list":[{"id":"16","name":"P","area_list":[
        {"id":101,"parent_id":"16","name":"A"},{"id":"102","parent_id":16,"name":"B"}
    ]}]})").get<LiveFullAreaResultWrapper>().list;
    const auto cached = json(catalog).get<LiveFullAreaListResult>();
    assert(cached.size() == 1 && cached.front().id == 16);
    const auto& areas = cached.front().area_list;
    assert(areas.size() == 2 && areas[0].parent_id == 16 && areas[1].id == 102);
    const auto room = json::parse(R"({"id":1,"area_id":"101","parent_id":"16"})").get<LiveVideoResult>();
    assert(room.parent_area_id == 16 && room.area_id == 101);
    assert(json::parse(R"({"parent_area_id":16,"parent_id":6})").get<LiveVideoResult>().parent_area_id == 16);
    for (const auto& row : json::parse(R"([{},{"area_id":null},{"area_id":-1},{"area_id":2147483648},
                                          {"area_id":"99999999999999"},{"area_id":"12x"}])")) {
        assert(row.get<LiveVideoResult>().area_id == 0);
    }
    LiveAreas rules;
    rules.set(0, areas, 0, true);
    rules.set(16, areas, 999, true);
    assert(rules.parents.empty() && rules.children.empty());
    rules.set(16, areas, 0, true);
    assert(rules.blocked(room.parent_area_id, room.area_id) && rules.blocked(16, 999));
    assert(!rules.blocked(0) && !rules.blocked(5, 88));
    rules.set(16, areas, 101, false);
    assert(!rules.blocked(16, 101) && rules.blocked(16, 102) && rules.blocked(0, 102));
    rules.set(16, areas, 101, true);
    assert(rules.parents.count(16) && rules.children.empty());
    rules.set(16, areas, 0, false);
    assert(!rules.blocked(16, 102) && rules.children.empty());
}

static void liveRoutes() {
    assert(selectLiveSources({}, 0).routes.empty());
    LiveStreamFormatCodec low{"avc", 80, {80, 150}, "/low", {{"https://a", "", 60}}};
    LiveStreamFormatCodec high{"hevc", 150, {80, 150}, "/high",
        {{"https://a", "?1", 60}, {"https://a", "?1", 60}, {"https://b", "?2", 60}}};
    LiveStreamFormatCodec fallback{"avc", 150, {150}, "/other", {{"https://c", "", 60}}};
    LivePlayUrl play{{}, {{"http_stream", {{"flv", {low, high, fallback}}}}}};
    auto selected = selectLiveSources(play, 150);
    assert(selected.current_qn == 150 && selected.routes.size() == 3);
    assert(selected.routes[0].url == "https://a/high?1" && selected.routes[1].url == "https://b/high?2");
    assert(selected.routes[2].codec == "avc");
    assert(selectLiveSources(play, 999).current_qn == 80);
}

int main() {
    recommendations();
    liveAreas();
    liveRoutes();
    std::cout << "Shared recommendations, live areas and stream routes passed\n";
}
