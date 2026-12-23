#include <algorithm>
#include <borealis/core/application.hpp>
#include <borealis/core/thread.hpp>
#include <borealis/views/cells/cell_bool.hpp>
#include <borealis/views/cells/cell_detail.hpp>
#include <borealis/views/label.hpp>
#include <borealis/views/scrolling_frame.hpp>

#include "bilibili.h"
#include "fragment/settings_filter.hpp"
#include "utils/config_helper.hpp"
#include "view/selector_cell.hpp"

SettingsFilter::SettingsFilter() {
    inflateFromXMLRes("xml/fragment/settings_filter.xml");
    auto& config = ProgramConfig::instance();
    advertisements->init("过滤首页广告 / 推广", config.getBoolOption(SettingItem::HOME_FILTER_ADS), [](bool enabled) {
        ProgramConfig::instance().setSettingItem(SettingItem::HOME_FILTER_ADS, enabled);
        brls::Logger::info("WiliwiliFilter home-ads enabled={}", enabled);
    });
    parentArea->init("选择直播大区", {"正在获取…"}, 0, [this](int index) { showParent(index); });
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
    status->setText("正在获取直播分区…");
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
                status->setText("暂未获取到直播分区，请重新获取。");
                return;
            }
            ProgramConfig::instance().setSettingItem(SettingItem::LIVE_AREA_CATALOG, catalogResult);
            showAreas(std::move(catalogResult));
        });
    }, [ASYNC_TOKEN](const std::string& error, int) {
        brls::sync([ASYNC_TOKEN, error]() {
            ASYNC_RELEASE
            loading = false;
            status->setText("获取失败，请重新获取；已有缓存仍可编辑。");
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
    status->setText(fmt::format("已加载 {} 个大区、{} 个子分区 · 勾选后自动保存", catalog.size(), childCount));
    brls::Logger::info("WiliwiliFilter catalog parents={} children={}", catalog.size(), childCount);
    parentArea->setData(std::move(names));
    parentArea->setSelection(selection, true);
    parentArea->setActionsAvailable(true);
    if (!unchanged || rowCells.empty()) {
        showParent(selection);
    }
}

void SettingsFilter::showParent(int index) {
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
        std::string title = "屏蔽整个「" + parent.name + "」大区";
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
    if (config.liveParentAreaFilter.count(parent.id) != 0) {
        return true;
    }
    if (index == 0) {
        return false;
    }
    return config.liveAreaFilter.count(parent.area_list[index - 1].id) != 0;
}

void SettingsFilter::setBlocked(size_t index, bool blocked) {
    auto& config = ProgramConfig::instance();
    const auto& parent = catalog[selectedParentIndex];
    if (index == 0) {
        if (blocked) {
            config.liveParentAreaFilter.insert(parent.id);
        } else {
            config.liveParentAreaFilter.erase(parent.id);
        }
        for (const auto& area : parent.area_list) {
            config.liveAreaFilter.erase(area.id);
        }
    } else {
        if (config.liveParentAreaFilter.erase(parent.id) != 0) {
            for (const auto& area : parent.area_list) {
                config.liveAreaFilter.insert(area.id);
            }
        }
        int areaId = parent.area_list[index - 1].id;
        if (blocked) {
            config.liveAreaFilter.insert(areaId);
        } else {
            config.liveAreaFilter.erase(areaId);
        }
        if (std::all_of(parent.area_list.begin(), parent.area_list.end(), [&config](const auto& area) {
                return config.liveAreaFilter.count(area.id) != 0;
            })) {
            config.liveParentAreaFilter.insert(parent.id);
            for (const auto& area : parent.area_list) {
                config.liveAreaFilter.erase(area.id);
            }
        }
    }
    config.setSettingItem(SettingItem::LIVE_PARENT_AREA_FILTER, config.liveParentAreaFilter, false);
    config.setSettingItem(SettingItem::LIVE_AREA_FILTER, config.liveAreaFilter);
    for (size_t row = 0; row < rowCells.size(); row++) {
        rowCells[row]->setOn(isBlocked(row), false);
    }
    brls::Logger::info("WiliwiliFilter selection parent={} row={} blocked={}", parent.id, index, blocked);
}

brls::View* SettingsFilter::create() { return new SettingsFilter(); }
