/*
 * fcitx5-umode 插件主体声明
 *
 * 职责：
 *   - 注册 fcitx5 addon "umode"：配置项 Enabled、按 InputContext 保存的 U 模式状态
 *   - 在 PreInputMethod 阶段监听按键：拼音状态无预编辑时按 u 进入 U 模式，
 *     激活期间接管按键（候选选择/翻页/退格/取消/字符输入）
 *   - 通过输入面板显示预编辑、提示文字与候选列表（CommonCandidateList）
 *
 * 设计约束（详见 docs/plan/2026-12-25-umode-plan.md）：
 *   - 不 fork/替换系统拼音插件，仅作为独立 addon 在 PreInputMethod 阶段拦截按键
 *   - 仅在当前输入法条目为 "pinyin" 且 panel preedit 与 client preedit 均为空时触发，
 *     避免打断正常拼音输入（含正在拼写时按到的 u）
 *   - 数据懒加载：首次进入 U 模式时才读 data 文件；加载失败只告警、不消费按键
 *   - 候选页大小/翻页/高亮按键优先跟随 fcitx5 拼音插件配置，读不到时退回全局默认
 *     （见 loadPinyinSettings）
 */

#ifndef FCITX5_UMODE_UMODE_H_
#define FCITX5_UMODE_UMODE_H_

#include "lookup.h"

#include <fcitx-config/configuration.h>
#include <fcitx-config/iniparser.h>
#include <fcitx-utils/key.h>
#include <fcitx/addoninstance.h>
#include <fcitx/event.h>
#include <fcitx/inputcontextproperty.h>
#include <fcitx/instance.h>

#include <memory>
#include <string>
#include <vector>

namespace fcitx {

class InputContext;
class Instance;
class UModeState;

/** 插件配置（fcitx5-configtool 附加组件页可开关）。 */
FCITX_CONFIGURATION(
    UModeConfig,
    Option<bool> enabled{this, "Enabled", "启用 U 模式", true};);

/**
 * fcitx5 U 模式插件 addon 实例。
 *
 * 生命周期由 AddonManager 管理；所有修改 UI 的逻辑都在主线程事件回调中执行。
 */
class UMode final : public AddonInstance {
public:
    explicit UMode(Instance *instance);
    ~UMode() override;

    /** 当前配置（供 fcitx5 配置框架读写）。 */
    const UModeConfig &config() const { return config_; }
    Instance *instance() { return instance_; }

    const Configuration *getConfig() const override { return &config_; }
    void setConfig(const RawConfig &config) override;
    void reloadConfig() override;

    /** InputContext 状态工厂（测试/候选 Word 访问用）。 */
    auto &factory() { return factory_; }

    /**
     * 提交选中的候选并退出 U 模式（数字键/空格/鼠标点击共用入口）。
     *
     * @param inputContext 当前输入上下文
     * @param text         要提交的汉字（UTF-8）
     */
    void commitCandidate(InputContext *inputContext, const std::string &text);

private:
    /** 退出 U 模式并清空预编辑/候选项（若当前未激活则什么都不做）。 */
    void resetState(InputContext *inputContext);

    /** 根据当前状态刷新预编辑、提示文字与候选列表。 */
    void updateUI(InputContext *inputContext);

    /**
     * 懒加载数据文件（用户目录或系统目录下 fcitx5/umode 里的三份 TSV）。
     *
     * @return 数据可用返回 true；失败时记录一次 warning 并永久降级返回 false
     */
    bool ensureDataLoaded();

    /**
     * 读取候选操作相关设置：优先跟随 fcitx5 拼音自身配置
     * （PageSize/PrevPage/NextPage/PrevCandidate/NextCandidate），读不到时退回全局默认，
     * 并额外兼容主键盘 + 与小键盘 +/-。
     */
    void loadPinyinSettings();

    /** 处理 U 模式激活期间的按键事件。 */
    void handleActiveKey(KeyEvent &keyEvent);

    /**
     * 处理候选列表相关的按键（数字选择、空格/回车、翻页、高亮移动）。
     *
     * @return 已处理并消费按键返回 true；未匹配返回 false 由调用方继续处理
     */
    bool handleCandidateKey(KeyEvent &keyEvent);

    UModeConfig config_;
    Instance *instance_;
    std::vector<std::unique_ptr<HandlerTableEntry<EventHandler>>> eventHandlers_;
    FactoryFor<UModeState> factory_;
    umode::DataIndex data_;
    bool dataLoadFailed_ = false;
    KeyList selectionKeys_;
    // 候选列表交互设置：每次进入 U 模式时按拼音配置刷新，U 模式期间保持不变。
    int pageSize_ = 5;
    KeyList prevPageKeys_;
    KeyList nextPageKeys_;
    KeyList prevCandidateKeys_;
    KeyList nextCandidateKeys_;
};

} // namespace fcitx

#endif // FCITX5_UMODE_UMODE_H_
