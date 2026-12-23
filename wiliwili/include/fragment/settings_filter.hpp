#pragma once

#include <borealis/core/bind.hpp>
#include <borealis/core/box.hpp>
#include "bilibili/result/home_live_result.h"
#include "view/auto_tab_frame.hpp"

namespace brls {
class Label;
class BooleanCell;
class DetailCell;
class ScrollingFrame;
}
class BiliSelectorCell;

class SettingsFilter : public AttachedView {
public:
    SettingsFilter();
    static brls::View* create();

private:
    void loadAreas();
    void showAreas(bilibili::LiveFullAreaListResult areas);
    void showParent(int index);
    bool isBlocked(size_t index) const;
    void setBlocked(size_t index, bool blocked);
    bool loading = false;
    int selectedParentId = 16;
    int selectedParentIndex = 0;
    bilibili::LiveFullAreaListResult catalog;
    std::vector<brls::BooleanCell*> rowCells;
    BRLS_BIND(brls::BooleanCell, advertisements, "filter/ads");
    BRLS_BIND(brls::DetailCell, refresh, "filter/refresh");
    BRLS_BIND(brls::Label, status, "filter/status");
    BRLS_BIND(BiliSelectorCell, parentArea, "filter/parent");
    BRLS_BIND(brls::Box, areaRows, "filter/areas");
    BRLS_BIND(brls::ScrollingFrame, areaScroll, "filter/scroll");
};
