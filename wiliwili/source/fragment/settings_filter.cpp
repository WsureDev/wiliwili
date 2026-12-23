#include <algorithm>
#include <borealis/core/application.hpp>
#include <borealis/core/i18n.hpp>
#include <borealis/core/thread.hpp>
#include <borealis/views/cells/cell_bool.hpp>
#include <borealis/views/cells/cell_detail.hpp>
#include <borealis/views/label.hpp>
#include <borealis/views/scrolling_frame.hpp>

#include "bilibili.h"
#include "fragment/settings_filter.hpp"
#include "utils/config_helper.hpp"
#include "view/selector_cell.hpp"

using namespace brls::literals;

SettingsFilter::SettingsFilter() {
    inflateFromXMLRes("xml/fragment/settings_filter.xml");
    auto& config = ProgramConfig::instance();
    advertisements->init("wiliwili/setting/content_filter/ads"_i18n, config.getBoolOption(SettingItem::HOME_FILTER_ADS), [](bool enabled) {
        ProgramConfig::instance().setSettingItem(SettingItem::HOME_FILTER_ADS, enabled);
        brls::Logger::info("WiliwiliFilter home-ads enabled={}", enabled);
    });
    parentArea->init("wiliwili/setting/content_filter/select"_i18n, {"wiliwili/setting/content_filter/loading"_i18n}, 0, [this](int index) { showParent(index); });
    parentArea->setActionsAvailable(false);
    refresh->registerClickAction([this](brls::View*) {
        loadAreas();
        return true;
    });
    auto cached = config.getSettingItem(SettingItem::LIVE_AREA_CATALOG, bilibili::LiveFullAreaListResult{});
    if (!cached.empty()) {
        showAreas(std::move(cached));
    }
    loadAreas();
}

void SettingsFilter::loadAreas() {
    if (loading) {
        return;
    }
    loading = true;
    status->setText("wiliwili/setting/content_filter/fetching"_i18n);
    ASYNC_RETAIN
    BILI::get_live_area_list([ASYNC_TOKEN](const bilibili::LiveFullAreaResultWrapper& result) {
        brls::sync([ASYNC_TOKEN, catalogResult = result.list]() mutable {
            ASYNC_RELEASE
            loading = false;
            catalogResult.erase(std::remove_if(catalogResult.begin(), catalogResult.end(), [](const auto& area) {
                return area.id == 0;
            }), catalogResult.end());
            for (auto& parent : catalogResult) {
                auto& children = parent.area_list;
                children.erase(std::remove_if(children.begin(), children.end(), [](const auto& area) {
                    return area.id == 0;
                }), children.end());
            }
            if (catalogResult.empty()) {
                status->setText("wiliwili/setting/content_filter/empty"_i18n);
                return;
            }
            ProgramConfig::instance().setSettingItem(SettingItem::LIVE_AREA_CATALOG, catalogResult);
            showAreas(std::move(catalogResult));
        });
    }, [ASYNC_TOKEN](const std::string& error, int) {
        brls::sync([ASYNC_TOKEN, error]() {
            ASYNC_RELEASE
            loading = false;
            status->setText("wiliwili/setting/content_filter/failed"_i18n);
            brls::Logger::warning("WiliwiliFilter areas failed: {}", error);
        });
    });
}

void SettingsFilter::showAreas(bilibili::LiveFullAreaListResult catalogResult) {
    if (catalogResult.empty()) {
        return;
    }
    bool unchanged = nlohmann::json(catalog) == nlohmann::json(catalogResult);
    catalog = std::move(catalogResult);
    size_t childCount = 0;
    int selection = 0;
    std::vector<std::string> names;
    for (size_t index = 0; index < catalog.size(); index++) {
        const auto& parent = catalog[index];
        childCount += parent.area_list.size();
        names.push_back(parent.name);
        if (parent.id == selectedParentId) {
            selection = static_cast<int>(index);
        }
    }
    status->setText(fmt::format(fmt::runtime("wiliwili/setting/content_filter/summary"_i18n), catalog.size(), childCount));
    brls::Logger::info("WiliwiliFilter catalog parents={} children={}", catalog.size(), childCount);
    parentArea->setData(std::move(names));
    parentArea->setSelection(selection, true);
    parentArea->setActionsAvailable(true);
    if (!unchanged || rowCells.empty()) {
        showParent(selection);
    }
}

void SettingsFilter::showParent(int index) {
    if (index < 0 || static_cast<size_t>(index) >= catalog.size()) return;
    auto* focus = brls::Application::getCurrentFocus();
    while (focus) {
        if (focus == areaRows) {
            brls::Application::giveFocus(parentArea);
            break;
        }
        focus = focus->getParent();
    }
    rowCells.clear();
    areaRows->clearViews();
    selectedParentIndex = index;
    const auto& parent = catalog[index];
    selectedParentId = parent.id;
    for (size_t row = 0; row <= parent.area_list.size(); row++) {
        std::string title = fmt::format(fmt::runtime("wiliwili/setting/content_filter/block"_i18n), parent.name);
        if (row > 0) {
            title = "    " + parent.area_list[row - 1].name;
        }
        auto* cell = new brls::BooleanCell();
        cell->init(title, isBlocked(row), [this, row](bool blocked) { setBlocked(row, blocked); });
        areaRows->addView(cell);
        rowCells.push_back(cell);
    }
    areaScroll->setContentOffsetY(0, false);
}

bool SettingsFilter::isBlocked(size_t index) const {
    const auto& config = ProgramConfig::instance();
    const auto& parent = catalog[selectedParentIndex];
    return config.liveAreas.blocked(parent.id, index ? parent.area_list.at(index - 1).id : 0);
}

void SettingsFilter::setBlocked(size_t index, bool blocked) {
    auto& config = ProgramConfig::instance();
    const auto& parent = catalog.at(selectedParentIndex);
    if (index > parent.area_list.size()) return;
    config.liveAreas.set(parent.id, parent.area_list, index ? parent.area_list[index - 1].id : 0, blocked);
    config.setSettingItem(SettingItem::LIVE_PARENT_AREA_FILTER, config.liveAreas.parents, false);
    config.setSettingItem(SettingItem::LIVE_AREA_FILTER, config.liveAreas.children);
    for (size_t row = 0; row < rowCells.size(); row++) {
        rowCells[row]->setOn(isBlocked(row), false);
    }
    brls::Logger::info("WiliwiliFilter selection parent={} row={} blocked={}", parent.id, index, blocked);
}

brls::View* SettingsFilter::create() { return new SettingsFilter(); }
