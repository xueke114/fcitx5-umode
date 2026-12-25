/*
 * fcitx5-umode 集成测试（in-process，不触碰用户真实 fcitx5/显示/DBus）
 *
 * 做法（参考 fcitx5 源码 test/testquickphrase.cpp）：
 *   - 在 build/testenv 下生成隔离的 addon 配置（umode 指向本构建的 libumode.so，
 *     testfrontend 指向系统 libtestfrontend.so）和 umode 数据副本
 *   - 通过 setupTestingEnvironment 把 XDG/FCITX 路径全部指向隔离目录或只读系统目录，
 *     用户真实配置目录不会被读取/写入
 *   - 进程内创建 fcitx::Instance（--disable=all --enable=umode,pinyin,punctuation,testfrontend），
 *     通过 InputMethodManager 构造测试分组（pinyin 为默认输入法）
 *   - 用 testfrontend 的 createInputContext/keyEvent/pushCommitExpectation 模拟键盘输入，
 *     断言提交结果与输入面板状态
 *
 * 覆盖场景（对应 docs/plan/2026-12-25-umode-plan.md §8.2）：
 *   拆字（精确/多拆法/分隔符/数字选择）、笔画（精确/前缀）、Tab 高亮、翻页、
 *   Esc 取消、退格删空退出、失焦重置、正常拼音不受影响、禁用开关、
 *   非拼音输入法不触发、提示/预编辑文本。
 */

#include <fcitx-utils/eventdispatcher.h>
#include <fcitx-utils/key.h>
#include <fcitx-utils/standardpath.h>
#include <fcitx-utils/testing.h>
#include <fcitx/addoninstance.h>
#include <fcitx/addonmanager.h>
#include <fcitx/candidatelist.h>
#include <fcitx/inputcontext.h>
#include <fcitx/inputcontextmanager.h>
#include <fcitx/inputmethodentry.h>
#include <fcitx/inputmethodgroup.h>
#include <fcitx/inputmethodmanager.h>
#include <fcitx/inputpanel.h>
#include <fcitx/instance.h>
#include <fcitx/text.h>

#include "testfrontend_public.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

using namespace fcitx;

namespace {

int g_failures = 0;

/** 断言条件成立；失败时记录并打印位置信息。 */
#define CHECK(condition, message)                                              \
    do {                                                                       \
        if (!(condition)) {                                                    \
            ++g_failures;                                                      \
            std::cerr << "FAIL " << __FILE__ << ":" << __LINE__ << ": "        \
                      << (message) << std::endl;                               \
        }                                                                      \
    } while (0)

namespace fs = std::filesystem;

/** 读取文本文件全部内容（失败返回空串）。 */
std::string readFile(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return {};
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

/** 写入文本文件，自动创建父目录。 */
bool writeFile(const fs::path &path, const std::string &content) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << content;
    return static_cast<bool>(out);
}

/**
 * 准备隔离测试环境目录 build/testenv：
 *   testenv/addon/testfrontend.conf  -> 系统 libtestfrontend
 *   testenv/addon/umode.conf         -> 本构建 libumode.so（绝对路径，不含 .so 后缀）
 *   testenv/umode/{chaizi,strokes,ranks}.tsv -> data 副本
 */
bool prepareTestEnvironment() {
    const fs::path envDir = UMODE_TEST_ENV_DIR;
    const fs::path buildDir = UMODE_BUILD_DIR;
    const fs::path sourceDataDir = UMODE_SOURCE_DATA_DIR;
    std::error_code ec;
    fs::create_directories(envDir / "addon", ec);
    fs::create_directories(envDir / "umode", ec);
    if (ec) {
        std::cerr << "无法创建测试环境目录 " << envDir << ": " << ec.message() << std::endl;
        return false;
    }

    if (!writeFile(envDir / "addon" / "testfrontend.conf",
                   "[Addon]\n"
                   "Name=testfrontend\n"
                   "Type=SharedLibrary\n"
                   "Library=libtestfrontend\n"
                   "Category=Frontend\n")) {
        return false;
    }

    const std::string confTemplate =
        readFile(fs::path(UMODE_SOURCE_DIR) / "assets" / "addon" / "umode.conf.in");
    if (confTemplate.empty()) {
        std::cerr << "无法读取 umode.conf.in 模板" << std::endl;
        return false;
    }
    const std::string placeholder = "@UMODE_LIBRARY@";
    const std::string libraryPath = (buildDir / "libumode").string();
    std::string conf = confTemplate;
    size_t pos = conf.find(placeholder);
    if (pos == std::string::npos) {
        std::cerr << "umode.conf.in 缺少占位符 " << placeholder << std::endl;
        return false;
    }
    // 模板注释里也会出现占位符，需全部替换，确保 Library= 行被正确替换。
    while (pos != std::string::npos) {
        conf.replace(pos, placeholder.size(), libraryPath);
        pos = conf.find(placeholder, pos + libraryPath.size());
    }
    if (!writeFile(envDir / "addon" / "umode.conf", conf)) {
        return false;
    }

    for (const char *name : {"chaizi.tsv", "strokes.tsv", "ranks.tsv"}) {
        fs::copy_file(sourceDataDir / name, envDir / "umode" / name,
                      fs::copy_options::overwrite_existing, ec);
        if (ec) {
            std::cerr << "复制数据文件失败 " << name << ": " << ec.message() << std::endl;
            return false;
        }
    }
    return true;
}

/** 发送单个按键（按下，非 release）。 */
void sendKey(AddonInstance *testfrontend, const ICUUID &uuid, KeySym sym) {
    testfrontend->call<ITestFrontend::keyEvent>(uuid, fcitx::Key(sym), false);
}

/** 依次发送一串 ASCII 字符（字母/数字/单引号等的 keysym 与 ASCII 码相同）。 */
void sendText(AddonInstance *testfrontend, const ICUUID &uuid, const std::string &text) {
    for (const unsigned char ch : text) {
        sendKey(testfrontend, uuid, static_cast<KeySym>(ch));
    }
}

/** 读取输入面板预编辑（优先 clientPreedit，其次 panel preedit）。 */
std::string preeditText(fcitx::InputContext *ic) {
    const auto &client = ic->inputPanel().clientPreedit().toString();
    if (!client.empty()) {
        return client;
    }
    return ic->inputPanel().preedit().toString();
}

/** 判断输入面板提示是否是 U 模式提示（避免与正常拼音混淆）。 */
bool hasUModeAux(fcitx::InputContext *ic) {
    return ic->inputPanel().auxUp().toString().find("U模式") != std::string::npos;
}

/** 构造一个测试用输入法分组并设为当前分组。 */
void makeGroup(Instance *instance, const std::string &name, const std::string &defaultIM) {
    auto &imm = instance->inputMethodManager();
    imm.addEmptyGroup(name);
    InputMethodGroup group(name);
    group.setDefaultLayout("us");
    group.inputMethodList().emplace_back("keyboard-us");
    group.inputMethodList().emplace_back(defaultIM);
    group.setDefaultInputMethod(defaultIM);
    imm.setGroup(std::move(group));
    imm.setCurrentGroup(name);
}

/** 测试主体：在事件循环第一次调度时同步执行，结束时调用 instance->exit()。 */
void scheduleTests(fcitx::EventDispatcher *dispatcher, fcitx::Instance *instance) {
    dispatcher->schedule([dispatcher, instance]() {
        auto *testfrontend = instance->addonManager().addon("testfrontend");
        auto *umodeAddon = instance->addonManager().addon("umode");
        auto *pinyinAddon = instance->addonManager().addon("pinyin", true);
        if (!testfrontend || !umodeAddon || !pinyinAddon) {
            std::cerr << "加载 addon 失败: testfrontend=" << (testfrontend != nullptr)
                      << " umode=" << (umodeAddon != nullptr)
                      << " pinyin=" << (pinyinAddon != nullptr) << std::endl;
            ++g_failures;
            dispatcher->detach();
            instance->exit();
            return;
        }

        auto &imm = instance->inputMethodManager();
        CHECK(imm.entry("pinyin") != nullptr, "输入法列表中应存在 pinyin 条目");
        makeGroup(instance, "test", "pinyin");

        const ICUUID uuid = testfrontend->call<ITestFrontend::createInputContext>("umode-test");
        auto *ic = instance->inputContextManager().findByUUID(uuid);
        CHECK(ic != nullptr, "应能按 UUID 找到测试输入上下文");
        if (!ic) {
            dispatcher->detach();
            instance->exit();
            return;
        }
        ic->focusIn();
        const auto *entry = instance->inputMethodEntry(ic);
        CHECK(entry && entry->uniqueName() == "pinyin", "测试输入上下文当前输入法应为 pinyin");

        auto expectCommit = [&](const std::string &text) {
            testfrontend->call<ITestFrontend::pushCommitExpectation>(text);
        };
        auto key = [&](KeySym sym) { sendKey(testfrontend, uuid, sym); };
        auto keyChar = [&](char ch) { key(static_cast<KeySym>(static_cast<unsigned char>(ch))); };
        auto text = [&](const std::string &s) { sendText(testfrontend, uuid, s); };

        // 1) 拆字：umumu -> 林（空格选第一个）；同时检查提示/预编辑/候选文本。
        keyChar('u');
        CHECK(hasUModeAux(ic), "按 u 后应显示 U 模式提示");
        CHECK(ic->inputPanel().auxUp().toString() == "U模式", "初始 auxUp 应为 U模式");
        text("mumu");
        CHECK(hasUModeAux(ic), "输入过程中应保持 U 模式提示");
        CHECK(ic->inputPanel().auxUp().toString() == "U模式：拆字", "拆字模式 auxUp 应为 U模式：拆字");
        CHECK(preeditText(ic) == "umumu", "拆字预编辑应为 umumu");
        auto list = ic->inputPanel().candidateList();
        CHECK(list && list->size() > 0, "mumu 应有候选");
        if (list && list->size() > 0) {
            CHECK(list->label(0).toString().find("1") != std::string::npos,
                  "第一个候选标签应包含 1");
            CHECK(list->candidate(0).text().toString() == "林", "第一个候选应为 林");
            // 页大小应跟随拼音默认配置 PageSize=7（而不是全局默认 5）。
            CHECK(list->size() == 7, "mumu 第一页候选数应为 7（跟随拼音 PageSize）");
        }
        expectCommit("林");
        key(FcitxKey_space);
        CHECK(ic->inputPanel().empty(), "提交后输入面板应清空");

        // 2) 数字键选择：umumu + 2 -> 模（候选顺序 林/模/相）。
        expectCommit("模");
        text("umumu");
        key(FcitxKey_2);
        CHECK(ic->inputPanel().empty(), "数字选择提交后输入面板应清空");

        // 3) 分隔符：u'mu'mu + 空格 -> 林。
        expectCommit("林");
        text("u'mu'mu");
        CHECK(preeditText(ic) == "u'mu'mu", "含分隔符的预编辑应原样显示");
        key(FcitxKey_space);

        // 4) 想：直接部件 xiangxin 与完全拆分 mumuxin 都能命中。
        expectCommit("想");
        text("uxiangxin");
        key(FcitxKey_space);
        expectCommit("想");
        text("umumuxin");
        key(FcitxKey_space);

        // 5) 淼：shuishuishui。
        expectCommit("淼");
        text("ushuishuishui");
        key(FcitxKey_space);

        // 5b) 薮：caoshu 第 6 个候选（页大小 7 时应在第一页可见，用数字 6 选择）。
        expectCommit("薮");
        text("ucaoshu");
        auto caoshuList = ic->inputPanel().candidateList();
        CHECK(caoshuList && caoshuList->size() == 7, "caoshu 第一页应有 7 个候选");
        if (caoshuList && caoshuList->size() > 5) {
            CHECK(caoshuList->candidate(5).text().toString() == "薮",
                  "caoshu 第 6 个候选应为 薮");
        }
        key(FcitxKey_6);

        // 5c) 懋：mumaomuxin（木+矛+木+心）。
        expectCommit("懋");
        text("umumaomuxin");
        key(FcitxKey_space);

        // 6) 生僻字 靐：leileilei；先按超界数字 9 应被忽略不提交，再空格提交首个候选。
        expectCommit("靐");
        text("uleileilei");
        key(FcitxKey_9);
        CHECK(ic->inputPanel().candidateList() != nullptr, "超界数字不应退出 U 模式");
        key(FcitxKey_space);

        // 7) 笔画：hspn -> 木（完整匹配在前）；hs -> 丁（完整匹配排在更长的前缀匹配前）。
        keyChar('u');
        text("hspn");
        CHECK(ic->inputPanel().auxUp().toString() == "U模式：笔画", "笔画模式 auxUp 应为 U模式：笔画");
        CHECK(preeditText(ic) == "uhspn", "笔画预编辑应为 uhspn");
        auto hspnList = ic->inputPanel().candidateList();
        CHECK(hspnList && hspnList->size() > 0, "hspn 应有候选");
        if (hspnList && hspnList->size() > 0) {
            CHECK(hspnList->candidate(0).text().toString() == "木", "hspn 第一个候选应为 木");
        }
        expectCommit("木");
        key(FcitxKey_space);

        expectCommit("丁");
        text("uhs");
        key(FcitxKey_space);

        // 8) Tab 移动高亮：uhs 候选为 丁/十/丅...，Tab 后空格应提交第二个 十。
        expectCommit("十");
        text("uhs");
        key(FcitxKey_Tab);
        key(FcitxKey_space);

        // 9) 翻页：uh 超过一页；=、+、Down 向后翻页，-、Up 向前翻页（不提交），随后 Esc 退出。
        keyChar('u');
        text("h");
        auto hList = ic->inputPanel().candidateList();
        CHECK(hList != nullptr, "uh 应有候选列表");
        if (hList && hList->toPageable()) {
            auto *pageable = hList->toPageable();
            CHECK(pageable->hasNext(), "uh 候选应有下一页");
            const int pageBefore = pageable->currentPage();
            auto currentPage = [&]() {
                auto currentList = ic->inputPanel().candidateList();
                if (!currentList || !currentList->toPageable()) {
                    return -1;
                }
                return currentList->toPageable()->currentPage();
            };
            key(FcitxKey_equal);
            CHECK(currentPage() == pageBefore + 1, "= 应翻到下一页");
            key(FcitxKey_plus);
            CHECK(currentPage() == pageBefore + 2, "+ 应翻到下一页");
            key(FcitxKey_Down);
            CHECK(currentPage() == pageBefore + 3, "Down 应翻到下一页");
            key(FcitxKey_minus);
            CHECK(currentPage() == pageBefore + 2, "- 应翻回上一页");
            key(FcitxKey_Up);
            CHECK(currentPage() == pageBefore + 1, "Up 应翻回上一页");
        }
        key(FcitxKey_Escape);
        CHECK(ic->inputPanel().empty(), "Esc 退出后输入面板应清空");

        // 10) Esc 取消不提交；随后还能正常进入 U 模式提交。
        keyChar('u');
        text("mumu");
        CHECK(hasUModeAux(ic), "Esc 前应处于 U 模式");
        key(FcitxKey_Escape);
        CHECK(ic->inputPanel().empty(), "Esc 取消后输入面板应清空");
        expectCommit("木");
        text("uhspn");
        key(FcitxKey_space);

        // 11) 退格：逐字删除，删空后退出 U 模式（输入面板清空），随后可重新进入。
        keyChar('u');
        text("mumu");
        for (int i = 0; i < 4; ++i) {
            key(FcitxKey_BackSpace);
        }
        CHECK(ic->inputPanel().empty(), "退格删空后应退出 U 模式并清空面板");
        expectCommit("林");
        text("umumu");
        key(FcitxKey_space);

        // 12) 失焦重置：失焦会清空预编辑与状态，重新聚焦后重新输入仍正常。
        keyChar('u');
        text("mumu");
        CHECK(hasUModeAux(ic), "失焦前应处于 U 模式");
        ic->focusOut();
        CHECK(ic->inputPanel().empty(), "失焦后输入面板应清空");
        ic->focusIn();
        expectCommit("林");
        text("umumu");
        key(FcitxKey_space);

        // 13) 正常拼音不受影响：拼写中的 u 不触发 U 模式（shu 的 u），且拼音候选正常提交。
        text("shu");
        CHECK(!hasUModeAux(ic), "拼音拼写中的 u 不应触发 U 模式");
        key(FcitxKey_Escape);
        CHECK(ic->inputPanel().empty(), "Esc 应清空拼音预编辑");
        expectCommit("你好");
        text("nihao");
        key(FcitxKey_space);

        // 14) 配置开关：Enabled=False 时按 u 不进入 U 模式；恢复后可正常使用。
        fcitx::RawConfig disabledConfig;
        disabledConfig.setValueByPath("Enabled", "False");
        umodeAddon->setConfig(disabledConfig);
        keyChar('u');
        CHECK(!hasUModeAux(ic), "禁用后按 u 不应进入 U 模式");
        key(FcitxKey_Escape);
        fcitx::RawConfig enabledConfig;
        enabledConfig.setValueByPath("Enabled", "True");
        umodeAddon->setConfig(enabledConfig);
        expectCommit("林");
        text("umumu");
        key(FcitxKey_space);

        // 15) 非拼音输入法（双拼，条目名 shuangpin）下按 u 不触发 U 模式。
        // 键盘类输入法属于 fcitx5 静态内置 addon，测试进程未注册静态 addon；
        // 双拼与拼音共用同一引擎且条目名为 shuangpin，同样能验证 uniqueName 限制。
        makeGroup(instance, "shuangpin", "shuangpin");
        const ICUUID spUuid =
            testfrontend->call<ITestFrontend::createInputContext>("umode-test-shuangpin");
        auto *spIc = instance->inputContextManager().findByUUID(spUuid);
        CHECK(spIc != nullptr, "应能创建 shuangpin 测试输入上下文");
        if (spIc) {
            spIc->focusIn();
            const auto *spEntry = instance->inputMethodEntry(spIc);
            CHECK(spEntry && spEntry->uniqueName() == "shuangpin",
                  "新输入上下文当前输入法应为 shuangpin");
            sendKey(testfrontend, spUuid, FcitxKey_u);
            CHECK(!hasUModeAux(spIc), "shuangpin 下按 u 不应触发 U 模式");
            spIc->focusOut();
        }

        dispatcher->schedule([dispatcher, instance]() {
            dispatcher->detach();
            instance->exit();
        });
    });
}

} // namespace

int main() {
    if (!prepareTestEnvironment()) {
        return 2;
    }

    // 隔离环境：不读取用户真实配置/数据；只读系统 addon 与拼音数据。
    // 系统路径从 fcitx5 编译期安装路径读取，避免写死发行版目录。
    const char *addonDirRaw = StandardPath::fcitxPath("addondir");
    const char *pkgDataDirRaw = StandardPath::fcitxPath("pkgdatadir");
    const std::string systemAddonDir =
        addonDirRaw ? addonDirRaw : "/usr/lib/x86_64-linux-gnu/fcitx5";
    const std::string systemPkgDataDir = pkgDataDirRaw ? pkgDataDirRaw : "/usr/share/fcitx5";
    fcitx::setupTestingEnvironment(
        "", {systemAddonDir, UMODE_BUILD_DIR}, {UMODE_TEST_ENV_DIR, systemPkgDataDir});

    char arg0[] = "test_integration";
    char arg1[] = "--disable=all";
    char arg2[] = "--enable=umode,pinyin,punctuation,testfrontend";
    char *argv[] = {arg0, arg1, arg2};

    fcitx::Instance instance(FCITX_ARRAY_SIZE(argv), argv);
    instance.addonManager().registerDefaultLoader(nullptr);

    fcitx::EventDispatcher dispatcher;
    dispatcher.attach(&instance.eventLoop());
    scheduleTests(&dispatcher, &instance);
    instance.exec();

    if (g_failures > 0) {
        std::cerr << "test_integration: " << g_failures << " 项检查失败" << std::endl;
        return 1;
    }
    std::cout << "test_integration: 全部通过" << std::endl;
    return 0;
}
