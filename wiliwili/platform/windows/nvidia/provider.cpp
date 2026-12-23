#include "nvidia_video.hpp"
#include <borealis/views/cells/cell_bool.hpp>
#include "fragment/player_setting.hpp"
#include "view/selector_cell.hpp"
#include "utils/config_helper.hpp"
#include "view/mpv_core.hpp"

using namespace brls::literals;

ProgramConfig::OptionMap ProgramConfig::videoProcessorOptions() {
#ifdef WILI_NVIDIA_VIDEO_AUTO
    constexpr size_t enabled = 1;
#else
    constexpr size_t enabled = 0;
#endif
    return {
        {SettingItem::PLAYER_NVIDIA_VSR, {"player_nvidia_vsr", {}, {}, enabled}},
        {SettingItem::PLAYER_NVIDIA_FLOW, {"player_nvidia_flow", {}, {}, enabled}},
        {SettingItem::PLAYER_NVIDIA_SHARPNESS,
         {"player_nvidia_sharpness", {"0%", "25%", "50%", "75%", "100%"}, {0, 25, 50, 75, 100}, 2}},
        {SettingItem::PLAYER_NVIDIA_TARGET_FPS,
         {"player_nvidia_target_fps", {"60 FPS", "120 FPS", "144 FPS"}, {60, 120, 144}, 1}},
    };
}

namespace wiliwili::video {
ProcessorSelection createD3D11Processor(ID3D11Device* device) {
    auto& conf = ProgramConfig::instance();
    bool vsr = conf.getBoolOption(SettingItem::PLAYER_NVIDIA_VSR);
    bool flow = conf.getBoolOption(SettingItem::PLAYER_NVIDIA_FLOW);
    auto target = SettingItem::PLAYER_NVIDIA_TARGET_FPS;
    if (!vsr && !flow) return {};
    const unsigned fps = flow ? conf.getOptionData(target).rawOptionList.at(conf.getIntOptionIndex(target)) : 0;
    const int sharpness = vsr ? conf.getIntOption(SettingItem::PLAYER_NVIDIA_SHARPNESS) : 0;
    brls::Logger::info("NVIDIA video settings: RTX VSR={}, sharpness={}%, optical flow={}, target={}",
                       vsr, sharpness, flow, fps);
    return {std::make_unique<NvidiaVideo>(device, vsr, flow, sharpness), fps};
}
}  // namespace wiliwili::video

void PlayerSetting::setupVideoProcessor(brls::View* root) {
    auto& conf = ProgramConfig::instance();
    auto* overlay = dynamic_cast<PlayerSetting*>(root);
    if (auto* header = root->getView("setting/video/nvidia_header")) header->setVisibility(brls::Visibility::VISIBLE);
    if (auto* box = root->getView("setting/video/nvidia_box")) box->setVisibility(brls::Visibility::VISIBLE);
    // Older themes can contain switches without the new group or selectors.
    auto bind = [root, overlay, &conf](const char* toggleId, const char* selectorId, const std::string& title,
                              const std::string& optionTitle, SettingItem toggle, SettingItem setting) {
        auto* cell = dynamic_cast<BiliSelectorCell*>(root->getView(selectorId));
        if (cell) {
            if (overlay) overlay->registerHideBackground(cell);
            auto option = conf.getOptionData(setting);
            cell->setVisibility(conf.getBoolOption(toggle) ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
            cell->init(optionTitle, option.optionList, conf.getIntOptionIndex(setting), [setting, option](int index) {
                const int value = option.rawOptionList.at(index);
                ProgramConfig::instance().setSettingItem(setting, value);
                if (setting == SettingItem::PLAYER_NVIDIA_TARGET_FPS)
                    MPVCore::instance().setVideoTargetFps(value);
                else
                    MPVCore::instance().setVideoSharpness(value);
                return true;
            });
        }
        if (auto* button = dynamic_cast<brls::BooleanCell*>(root->getView(toggleId))) {
            if (overlay) overlay->registerHideBackground(button);
            button->setVisibility(brls::Visibility::VISIBLE);
            button->init(title, conf.getBoolOption(toggle), [toggle, cell](bool enabled) {
                ProgramConfig::instance().setSettingItem(toggle, enabled);
                if (cell) cell->setVisibility(enabled ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
                MPVCore::instance().configureVideoProcessor();
            });
        }
    };
    bind("setting/video/nvidia_flow", "setting/video/nvidia_target",
         "wiliwili/setting/app/playback/nvidia_flow"_i18n, "wiliwili/setting/app/playback/nvidia_target"_i18n,
         SettingItem::PLAYER_NVIDIA_FLOW, SettingItem::PLAYER_NVIDIA_TARGET_FPS);
    bind("setting/video/nvidia_vsr", "setting/video/nvidia_sharpness",
         "wiliwili/setting/app/playback/nvidia_vsr"_i18n, "wiliwili/setting/app/playback/nvidia_sharpness"_i18n,
         SettingItem::PLAYER_NVIDIA_VSR, SettingItem::PLAYER_NVIDIA_SHARPNESS);
}
