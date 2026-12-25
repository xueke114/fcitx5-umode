/*
 * fcitx5-umode 插件主体实现
 *
 * 状态机（每个 InputContext 独立一份 UModeState）：
 *   inactive --(拼音且无预编辑时按 u)--> active(buffer="")
 *   active: 字母/' 追加到 buffer；数字/空格/回车选候选提交；退格删到空退出；
 *           Esc 退出；Ctrl/Alt/Super 组合键退出并放行；其它键吞掉
 *
 * 事件阶段说明：
 *   - 触发与激活期间的按键都在 PreInputMethod 阶段处理，先于拼音引擎收到按键，
 *     因此不会出现拼音引擎先消费 'u' 或候选数字键的情况
 *   - 状态清理监听 InputContextReset / FocusOut / SwitchInputMethod（参考 quickphrase）
 *
 * 不直观约束：
 *   - 触发判据用 panel.preedit() 与 clientPreedit() 同时为空：fcitx5 拼音在
 *     PreeditMode=Composing pinyin 时只填 clientPreedit，在 No/Commit preview 时
 *     才填 panel preedit（见 fcitx5-chinese-addons/im/pinyin/pinyin.cpp）。
 *   - 激活期间无法预知用户接下来输入字母还是数字，所以统一先 keyEvent.filter()
 *     阻止后续阶段，再对实际处理的键 accept()（quickphrase/unicode 同款写法）。
 *   - Ctrl/Alt/Super 组合键必须在 filter() 之前判断并退出，否则会吞掉复制粘贴等快捷键。
 */

#include "umode.h"

#include <fcitx-config/rawconfig.h>
#include <fcitx-utils/i18n.h>
#include <fcitx-utils/log.h>
#include <fcitx-utils/standardpath.h>
#include <fcitx-utils/textformatflags.h>
#include <fcitx/addonfactory.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodentry.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx/text.h>
#include <fcitx/userinterface.h>

#include <algorithm>
#include <filesystem>

namespace fcitx {

/**
 * 每个输入上下文独立的 U 模式状态。
 *
 * reset() 同时负责清空输入面板并刷新界面，供 Esc/提交/失焦等所有退出路径复用。
 */
class UModeState : public InputContextProperty {
public:
    UModeState() = default;

    /** 退出 U 模式并清空预编辑、提示与候选列表。 */
    void reset(InputContext *ic) {
        active_ = false;
        buffer_.clear();
        ic->inputPanel().reset();
        ic->updatePreedit();
        ic->updateUserInterface(UserInterfaceComponent::InputPanel);
    }

    bool active_ = false;
    /** u 之后用户输入的原始字符（a-z 与分隔符 '），用于显示和查询。 */
    std::string buffer_;
};

namespace {

/**
 * U 模式候选词：选中时提交对应汉字并退出 U 模式。
 *
 * 不持有状态指针，只持有 addon 与提交文本，避免 InputContext 销毁后的悬垂引用。
 */
class UModeCandidateWord final : public CandidateWord {
public:
    UModeCandidateWord(UMode *owner, std::string text)
        : CandidateWord(Text(text)), owner_(owner), text_(std::move(text)) {}

    void select(InputContext *inputContext) const override {
        owner_->commitCandidate(inputContext, text_);
    }

private:
    UMode *owner_;
    std::string text_;
};

/** 判断按键是否带 Ctrl/Alt/Super 等“快捷键修饰符”（Shift 除外）。 */
bool hasShortcutModifier(const Key &key) {
    const KeyStates mask({KeyState::Ctrl, KeyState::Alt, KeyState::Super,
                          KeyState::Super2, KeyState::Hyper, KeyState::Hyper2,
                          KeyState::Meta});
    return !!(key.states() & mask);
}

} // namespace

UMode::UMode(Instance *instance)
    : instance_(instance), factory_([](InputContext &) { return new UModeState(); }) {
    instance_->inputContextManager().registerProperty("umodeState", &factory_);

    // 数字选择键标签：1..9, 0（与 quickphrase 的 DigitSelection 一致）。
    const std::vector<KeySym> digitSyms = {
        FcitxKey_1, FcitxKey_2, FcitxKey_3, FcitxKey_4, FcitxKey_5,
        FcitxKey_6, FcitxKey_7, FcitxKey_8, FcitxKey_9, FcitxKey_0,
    };
    for (const auto sym : digitSyms) {
        selectionKeys_.emplace_back(sym);
    }
    // 初始值先用 fcitx5 全局设置，进入 U 模式时再读取拼音自身配置覆盖。
    pageSize_ = instance_->globalConfig().defaultPageSize();
    prevPageKeys_ = instance_->globalConfig().defaultPrevPage();
    nextPageKeys_ = instance_->globalConfig().defaultNextPage();
    prevCandidateKeys_ = instance_->globalConfig().defaultPrevCandidate();
    nextCandidateKeys_ = instance_->globalConfig().defaultNextCandidate();

    // 触发与激活期间的按键处理：必须在 PreInputMethod 阶段先于拼音引擎执行。
    eventHandlers_.emplace_back(instance_->watchEvent(
        EventType::InputContextKeyEvent, EventWatcherPhase::PreInputMethod,
        [this](Event &event) {
            auto &keyEvent = static_cast<KeyEvent &>(event);
            auto *ic = keyEvent.inputContext();
            auto *state = ic->propertyFor(&factory_);

            if (state->active_) {
                // 配置被关闭时，立即退出并让本次按键回到正常流程（不吞键）。
                if (!config_.enabled.value()) {
                    state->reset(ic);
                    return;
                }
                handleActiveKey(keyEvent);
                return;
            }

            if (!config_.enabled.value() || keyEvent.isRelease()) {
                return;
            }
            // 只认无修饰的小写 u；Key::check 会忽略 CapsLock/NumLock 等锁键状态。
            if (!keyEvent.key().check(FcitxKey_u)) {
                return;
            }
            const auto *entry = instance_->inputMethodEntry(ic);
            if (!entry || entry->uniqueName() != "pinyin") {
                return;
            }
            // 拼音正在拼写时（无论预编辑显示在 client 还是输入面板）不触发。
            const auto &panel = ic->inputPanel();
            if (!panel.preedit().empty() || !panel.clientPreedit().empty()) {
                return;
            }
            if (!ensureDataLoaded()) {
                return;
            }

            // 跟随拼音插件的页大小/翻页键/高亮移动键设置（每次进入时刷新）。
            loadPinyinSettings();
            state->active_ = true;
            state->buffer_.clear();
            keyEvent.filterAndAccept();
            updateUI(ic);
        }));

    // 失焦 / 重置 / 切换输入法时清空 U 模式状态，避免残留预编辑和候选。
    auto reset = [this](Event &event) {
        auto &icEvent = static_cast<InputContextEvent &>(event);
        auto *ic = icEvent.inputContext();
        auto *state = ic->propertyFor(&factory_);
        if (state->active_) {
            state->reset(ic);
        }
    };
    eventHandlers_.emplace_back(instance_->watchEvent(
        EventType::InputContextFocusOut, EventWatcherPhase::Default, reset));
    eventHandlers_.emplace_back(instance_->watchEvent(
        EventType::InputContextReset, EventWatcherPhase::Default, reset));
    eventHandlers_.emplace_back(instance_->watchEvent(
        EventType::InputContextSwitchInputMethod, EventWatcherPhase::Default,
        reset));

    reloadConfig();
}

UMode::~UMode() = default;

void UMode::reloadConfig() {
    readAsIni(config_, "conf/umode.conf");
}

void UMode::setConfig(const RawConfig &config) {
    config_.load(config, true);
    safeSaveAsIni(config_, "conf/umode.conf");
}

void UMode::resetState(InputContext *inputContext) {
    auto *state = inputContext->propertyFor(&factory_);
    if (state->active_) {
        state->reset(inputContext);
    }
}

void UMode::commitCandidate(InputContext *inputContext, const std::string &text) {
    inputContext->commitString(text);
    auto *state = inputContext->propertyFor(&factory_);
    if (state->active_) {
        state->reset(inputContext);
    }
}

bool UMode::ensureDataLoaded() {
    if (data_.loaded()) {
        return true;
    }
    if (dataLoadFailed_) {
        return false;
    }
    // 通过 StandardPath 定位数据目录：用户目录 ~/.local/share/fcitx5 优先，兼容系统级安装。
    const auto &standardPath = StandardPath::global();
    const std::string chaiziPath =
        standardPath.locate(StandardPath::Type::PkgData, "umode/chaizi.tsv");
    if (chaiziPath.empty()) {
        FCITX_WARN() << "UMode: cannot locate data file umode/chaizi.tsv; "
                        "U mode is disabled";
        dataLoadFailed_ = true;
        return false;
    }
    const std::string dataDir =
        std::filesystem::path(chaiziPath).parent_path().string();
    std::string error;
    if (!data_.load(dataDir, &error)) {
        FCITX_WARN() << "UMode: failed to load data from " << dataDir << ": "
                     << error << "; U mode is disabled";
        dataLoadFailed_ = true;
        return false;
    }
    FCITX_DEBUG() << "UMode: loaded data from " << dataDir
                  << " (component keys=" << data_.componentKeyCount()
                  << ", stroke keys=" << data_.strokeKeyCount()
                  << ", ranks=" << data_.rankCount() << ")";
    return true;
}

void UMode::loadPinyinSettings() {
    pageSize_ = instance_->globalConfig().defaultPageSize();
    prevPageKeys_ = instance_->globalConfig().defaultPrevPage();
    nextPageKeys_ = instance_->globalConfig().defaultNextPage();
    prevCandidateKeys_ = instance_->globalConfig().defaultPrevCandidate();
    nextCandidateKeys_ = instance_->globalConfig().defaultNextCandidate();

    // 优先跟随 fcitx5 拼音插件自身的配置，使 U 模式下的候选数量与翻页按键
    // 和平时拼音输入完全一致（拼音默认 PageSize=7、NextPage 含 equal/Down/KP_Down 等）。
    if (auto *pinyin = instance_->addonManager().addon("pinyin", false)) {
        if (const auto *config = pinyin->getConfig()) {
            RawConfig raw;
            config->save(raw);
            if (const auto *value = raw.valueByPath("PageSize")) {
                try {
                    const int size = std::stoi(*value);
                    if (size >= 1 && size <= 10) {
                        pageSize_ = size;
                    }
                } catch (...) {
                    // 配置值异常时保持全局默认页大小。
                }
            }
            auto loadKeyList = [&raw](const char *name, KeyList &target) {
                KeyList keys;
                raw.visitSubItems(
                    [&keys](const RawConfig &subConfig, const std::string &) {
                        if (!subConfig.value().empty()) {
                            Key key(subConfig.value());
                            if (key.isValid()) {
                                keys.push_back(key);
                            }
                        }
                        return true;
                    },
                    name);
                if (!keys.empty()) {
                    target = std::move(keys);
                }
            };
            loadKeyList("PrevPage", prevPageKeys_);
            loadKeyList("NextPage", nextPageKeys_);
            loadKeyList("PrevCandidate", prevCandidateKeys_);
            loadKeyList("NextCandidate", nextCandidateKeys_);
        }
    }

    // 主键盘 + 需要 Shift+=，归一化后符号是 plus（不在拼音的 equal 配置里）；
    // 小键盘 +/- 也一并兼容，避免用户按 + 无反应。
    auto appendUniqueKey = [](KeyList &keys, KeySym sym) {
        const Key key(sym);
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
            keys.push_back(key);
        }
    };
    appendUniqueKey(nextPageKeys_, FcitxKey_plus);
    appendUniqueKey(nextPageKeys_, FcitxKey_KP_Add);
    appendUniqueKey(prevPageKeys_, FcitxKey_KP_Subtract);
}

void UMode::handleActiveKey(KeyEvent &keyEvent) {
    auto *ic = keyEvent.inputContext();
    auto *state = ic->propertyFor(&factory_);

    // Ctrl/Alt/Super 等组合键：先退出 U 模式并放行给应用（不拦截复制粘贴等）。
    if (hasShortcutModifier(keyEvent.key())) {
        state->reset(ic);
        return;
    }

    // 其余按键先拦截，确保拼音引擎和客户端不会收到 U 模式内的操作键。
    keyEvent.filter();
    if (keyEvent.isRelease()) {
        return;
    }

    if (handleCandidateKey(keyEvent)) {
        return;
    }

    const Key &key = keyEvent.key();

    // 修饰键或带 Shift 等修饰的键（Tab/Shift+Tab 已在上面处理）一律吞掉。
    if (key.isModifier() || key.hasModifier()) {
        return;
    }

    // Esc：取消 U 模式，不提交任何内容。
    if (key.check(FcitxKey_Escape)) {
        keyEvent.accept();
        state->reset(ic);
        return;
    }

    // 回车：有候选则提交高亮候选，否则直接退出 U 模式（不提交裸 "u..."）。
    if (key.check(FcitxKey_Return) || key.check(FcitxKey_KP_Enter)) {
        keyEvent.accept();
        auto candidateList = ic->inputPanel().candidateList();
        if (candidateList && candidateList->size() > 0) {
            const int cursor = candidateList->cursorIndex();
            if (cursor >= 0 && cursor < candidateList->size()) {
                candidateList->candidate(cursor).select(ic);
                return;
            }
        }
        state->reset(ic);
        return;
    }

    // 退格：删除 buffer 末尾字符；删空后退出 U 模式（与需求确认一致）。
    if (key.check(FcitxKey_BackSpace)) {
        keyEvent.accept();
        if (state->buffer_.empty()) {
            state->reset(ic);
            return;
        }
        state->buffer_.pop_back();
        if (state->buffer_.empty()) {
            state->reset(ic);
        } else {
            updateUI(ic);
        }
        return;
    }

    // 小写字母：追加到 buffer。
    if (key.isLAZ()) {
        keyEvent.accept();
        state->buffer_.push_back(static_cast<char>('a' + (key.sym() - FcitxKey_a)));
        updateUI(ic);
        return;
    }

    // 单引号：仅作为拆字分隔符显示，查询时忽略。
    if (key.check(FcitxKey_apostrophe)) {
        keyEvent.accept();
        state->buffer_.push_back('\'');
        updateUI(ic);
        return;
    }

    // 其它按键（标点、未使用的数字、方向键、功能键等）：已 filter，静默吞掉。
}

bool UMode::handleCandidateKey(KeyEvent &keyEvent) {
    auto *ic = keyEvent.inputContext();
    const Key &key = keyEvent.key();
    auto candidateList = ic->inputPanel().candidateList();

    // 数字键 1-9/0：选择当前页对应候选（无修饰符，与候选标签一致）。
    const int digitIndex = key.digitSelection();
    if (digitIndex >= 0) {
        keyEvent.accept();
        if (candidateList && digitIndex < candidateList->size()) {
            candidateList->candidate(digitIndex).select(ic);
        }
        return true;
    }

    if (candidateList) {
        // 空格：有候选时提交当前高亮候选（默认第一个）；无候选时忽略。
        if (key.check(FcitxKey_space)) {
            keyEvent.accept();
            if (candidateList->size() > 0) {
                const int cursor = candidateList->cursorIndex();
                if (cursor >= 0 && cursor < candidateList->size()) {
                    candidateList->candidate(cursor).select(ic);
                }
            }
            return true;
        }

        // 上一页/下一页（跟随拼音配置，并兼容 +/小键盘 +/-）。
        if (key.checkKeyList(prevPageKeys_)) {
            auto *pageable = candidateList->toPageable();
            if (pageable) {
                if (!pageable->hasPrev()) {
                    if (pageable->usedNextBefore()) {
                        keyEvent.accept();
                        return true;
                    }
                } else {
                    keyEvent.accept();
                    pageable->prev();
                    ic->updateUserInterface(UserInterfaceComponent::InputPanel);
                    return true;
                }
            }
        }
        if (key.checkKeyList(nextPageKeys_)) {
            auto *pageable = candidateList->toPageable();
            if (pageable) {
                if (!pageable->hasNext()) {
                    if (pageable->usedNextBefore()) {
                        keyEvent.accept();
                        return true;
                    }
                } else {
                    keyEvent.accept();
                    pageable->next();
                    ic->updateUserInterface(UserInterfaceComponent::InputPanel);
                    return true;
                }
            }
        }

        // 候选高亮移动（默认 Tab / Shift+Tab，跟随拼音配置）。
        if (candidateList->size() > 0 && key.checkKeyList(prevCandidateKeys_)) {
            keyEvent.accept();
            if (auto *movable = candidateList->toCursorMovable()) {
                movable->prevCandidate();
                ic->updateUserInterface(UserInterfaceComponent::InputPanel);
            }
            return true;
        }
        if (candidateList->size() > 0 && key.checkKeyList(nextCandidateKeys_)) {
            keyEvent.accept();
            if (auto *movable = candidateList->toCursorMovable()) {
                movable->nextCandidate();
                ic->updateUserInterface(UserInterfaceComponent::InputPanel);
            }
            return true;
        }
    }
    return false;
}

void UMode::updateUI(InputContext *inputContext) {
    auto *state = inputContext->propertyFor(&factory_);
    auto &panel = inputContext->inputPanel();
    panel.reset();

    if (!state->active_) {
        inputContext->updatePreedit();
        inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
        return;
    }

    const std::string query = umode::stripSeparators(state->buffer_);
    const umode::QueryMode mode = umode::classifyQuery(query);

    // 候选列表：仅在查询有匹配时创建；候选上限由 DataIndex 强制（kDefaultCandidateLimit）。
    if (!query.empty() && mode != umode::QueryMode::None) {
        const auto candidates = data_.query(state->buffer_, umode::kDefaultCandidateLimit);
        if (!candidates.empty()) {
            auto candidateList = std::make_unique<CommonCandidateList>();
            candidateList->setPageSize(pageSize_);
            candidateList->setCursorPositionAfterPaging(CursorPositionAfterPaging::ResetToFirst);
            for (const auto &candidate : candidates) {
                candidateList->append<UModeCandidateWord>(this, candidate);
            }
            candidateList->setSelectionKey(selectionKeys_);
            candidateList->setGlobalCursorIndex(0);
            panel.setCandidateList(std::move(candidateList));
        }
    }

    // 预编辑："u" + 原始 buffer；有 client preedit 能力时嵌入客户端，否则显示在面板。
    const bool useClientPreedit =
        inputContext->capabilityFlags().test(CapabilityFlag::Preedit);
    const TextFormatFlags format =
        useClientPreedit ? TextFormatFlag::Underline : TextFormatFlag::NoFlag;
    Text preedit;
    preedit.append("u", format);
    if (!state->buffer_.empty()) {
        preedit.append(state->buffer_, format);
    }
    preedit.setCursor(static_cast<int>(1 + state->buffer_.size()));

    // 模式提示。
    Text auxUp;
    Text auxDown;
    if (state->buffer_.empty()) {
        auxUp.append("U模式");
        auxDown.append("部件拼音（如 shuishui）或笔画（h横 s竖 p撇 n捺 z折）");
    } else if (mode == umode::QueryMode::Stroke) {
        auxUp.append("U模式：笔画");
        auxDown.append("笔画：h横 s竖 p撇 n捺 z折");
    } else if (mode == umode::QueryMode::Component) {
        auxUp.append("U模式：拆字");
        auxDown.append("拆字：输入部件拼音，可用 ' 分隔");
    } else {
        auxUp.append("U模式");
        auxDown.append("部件拼音或笔画");
    }
    panel.setAuxUp(auxUp);
    panel.setAuxDown(auxDown);

    if (useClientPreedit) {
        panel.setClientPreedit(preedit);
    } else {
        panel.setPreedit(preedit);
    }
    inputContext->updatePreedit();
    inputContext->updateUserInterface(UserInterfaceComponent::InputPanel);
}

class UModeAddonFactory final : public AddonFactory {
public:
    AddonInstance *create(AddonManager *manager) override {
        return new UMode(manager->instance());
    }
};

} // namespace fcitx

FCITX_ADDON_FACTORY(fcitx::UModeAddonFactory)
