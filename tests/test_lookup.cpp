/*
 * fcitx5-umode 查询核心单元测试（无需 X/显示，也不需要加载 fcitx 实例）
 *
 * 覆盖：
 *   - 数据文件加载 / 缺失降级
 *   - 拆字精确匹配、前缀匹配与排序（精确在前）
 *   - 笔画精确匹配（hspn -> 木）与前缀匹配
 *   - 分隔符 ' 处理、模式判定、候选上限
 *
 * 用法：
 *   ./test_lookup [数据目录]
 * 数据目录优先级：命令行参数 > 环境变量 UMODE_DATA_DIR > 编译期 UMODE_DATA_DIR
 */

#include "lookup.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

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

/** 判断候选列表是否包含指定汉字。 */
bool contains(const std::vector<std::string> &candidates, const std::string &value) {
    for (const auto &candidate : candidates) {
        if (candidate == value) {
            return true;
        }
    }
    return false;
}

/** 打印候选列表（仅用于失败诊断）。 */
void dump(const char *label, const std::vector<std::string> &candidates) {
    std::cerr << label << " (" << candidates.size() << "):";
    for (const auto &candidate : candidates) {
        std::cerr << " [" << candidate << "]";
    }
    std::cerr << std::endl;
}

/** 查找指定汉字在候选列表中的下标；不存在返回 -1。 */
int indexOf(const std::vector<std::string> &candidates, const std::string &value) {
    for (size_t i = 0; i < candidates.size(); ++i) {
        if (candidates[i] == value) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

/** 测试空查询、分隔符和模式判定等纯函数。 */
void testClassify() {
    using umode::QueryMode;
    CHECK(umode::stripSeparators("mu'mu") == "mumu", "stripSeparators 应去掉 '");
    CHECK(umode::stripSeparators("'shui''shui'") == "shuishui", "stripSeparators 应去掉所有 '");
    CHECK(umode::stripSeparators("") == "", "stripSeparators 空串应返回空串");
    CHECK(umode::classifyQuery("") == QueryMode::None, "空查询应为 None");
    CHECK(umode::classifyQuery("hs") == QueryMode::Stroke, "hs 应为笔画模式");
    CHECK(umode::classifyQuery("hspnz") == QueryMode::Stroke, "hspnz 应为笔画模式");
    CHECK(umode::classifyQuery("shui") == QueryMode::Component, "shui 应为拆字模式");
    CHECK(umode::classifyQuery("mu") == QueryMode::Component, "mu 应为拆字模式");
    CHECK(umode::classifyQuery("h1") == QueryMode::None, "含非法字符应为 None");
    CHECK(umode::classifyQuery("mu'mu") == QueryMode::None, "未去分隔符的字符串应为 None");
}

/** 测试数据加载失败时的降级行为。 */
void testMissingData() {
    umode::DataIndex index;
    std::string error;
    CHECK(!index.load("/nonexistent/fcitx5-umode-data", &error), "不存在的目录应加载失败");
    CHECK(!index.loaded(), "加载失败后 loaded() 应为 false");
    CHECK(!error.empty(), "加载失败应返回错误信息");
    CHECK(index.query("mumu").empty(), "未加载数据时查询应为空");
}

/** 测试拆字查询（精确、前缀、分隔符、多音字、生僻字）。 */
void testComponent(const umode::DataIndex &index) {
    auto mumu = index.query("mumu");
    CHECK(!mumu.empty(), "mumu 应有候选");
    if (!mumu.empty()) {
        CHECK(mumu.front() == "林", "mumu 的第一个候选应为 林");
        if (mumu.front() != "林") {
            dump("mumu", mumu);
        }
    }
    CHECK(contains(mumu, "相"), "mumu 应包含 相（木目）");

    // 精确匹配应整体排在前缀匹配之前：林 在 想（mumuxin，前缀匹配）之前。
    const int linIndex = indexOf(mumu, "林");
    const int xiangIndex = indexOf(mumu, "想");
    CHECK(linIndex >= 0 && xiangIndex > linIndex, "精确匹配 林 应排在前缀匹配 想 之前");

    // 分隔符对查询透明。
    CHECK(index.query("mu'mu") == index.query("mumu"), "mu'mu 与 mumu 候选应一致");
    CHECK(index.query("'mu''mu'") == index.query("mumu"), "多余分隔符应被忽略");

    // 直接部件与完全拆分两种拆法都能命中 想（多音字/别名不参与，此处是结构拆解）。
    auto xiangxin = index.query("xiangxin");
    CHECK(!xiangxin.empty() && xiangxin.front() == "想", "xiangxin 第一个候选应为 想");
    auto mumuxin = index.query("mumuxin");
    CHECK(!mumuxin.empty() && mumuxin.front() == "想", "mumuxin 第一个候选应为 想");

    // 淼：水水水。
    auto miao = index.query("shuishuishui");
    CHECK(!miao.empty() && miao.front() == "淼", "shuishuishui 第一个候选应为 淼");
    CHECK(contains(index.query("shuizhui"), "淼"), "shuizhui（水沝）应包含 淼");

    // 生僻字：靐（雷雷雷）、龘（龍龍龍）。
    auto bing = index.query("leileilei");
    CHECK(!bing.empty() && bing.front() == "靐", "leileilei 第一个候选应为 靐");
    auto da = index.query("longlonglong");
    CHECK(!da.empty() && da.front() == "龘", "longlonglong 第一个候选应为 龘");

    // 橥（猪+木）：zhumu，其 IDS 带区域标注需正确解析。
    CHECK(contains(index.query("zhumu"), "橥"), "zhumu 应包含 橥");

    // 懋（木矛木心）：mumaomuxin。
    auto mao = index.query("mumaomuxin");
    CHECK(!mao.empty() && mao.front() == "懋", "mumaomuxin 第一个候选应为 懋");

    // 薮（艹+数）：caoshu 精确匹配应包含 薮（第 6 位由集成测试断言）。
    auto caoshu = index.query("caoshu");
    CHECK(contains(caoshu, "薮"), "caoshu 应包含 薮");

    // ü -> v 归一化：好 = 女+子，应能用 nvzi 命中（Unihan 读音 nǚ 归一化为 nv）。
    CHECK(contains(index.query("nvzi"), "好"), "nvzi 应包含 好");

    // 前缀匹配：mu 的结果包含所有 mumu 的精确候选，且都能匹配。
    auto mu = index.query("mu");
    CHECK(!mu.empty(), "mu 应有前缀候选");
    CHECK(contains(mu, "林"), "mu 前缀候选应包含 林");
    CHECK(contains(mu, "木") || contains(mu, "相"), "mu 前缀候选应包含 mu 开头的拆字字");

    // 无匹配。
    CHECK(index.query("zzzzzz").empty(), "zzzzzz 应无候选");
    CHECK(index.query("'").empty(), "只有分隔符应无候选");
    CHECK(index.query("").empty(), "空查询应无候选");
}

/** 测试笔画查询（精确在前、前缀排序、上限）。 */
void testStroke(const umode::DataIndex &index) {
    auto hspn = index.query("hspn");
    CHECK(!hspn.empty(), "hspn 应有候选");
    if (!hspn.empty()) {
        CHECK(hspn.front() == "木", "hspn 的第一个候选应为 木（完整笔画匹配）");
        if (hspn.front() != "木") {
            dump("hspn", hspn);
        }
    }
    CHECK(contains(hspn, "木"), "hspn 应包含 木");

    auto hs = index.query("hs");
    CHECK(!hs.empty(), "hs 应有候选");
    CHECK(hs.front() == "丁", "hs 的第一个候选应为 丁（按排名）");
    // hs 的完整匹配（2 画字）应排在前缀匹配（如 木 hspn 4 画）之前。
    const int dingIndex = indexOf(hs, "丁");
    const int hsWoodIndex = indexOf(hs, "木");
    CHECK(dingIndex >= 0 && hsWoodIndex > dingIndex, "2 画完整匹配应排在 4 画前缀匹配之前");

    // 完整匹配笔画序列的木应排在以 hspn 开头但更长的字前面（如 本/末/未）。
    const int woodIndex = indexOf(hspn, "木");
    const int benIndex = indexOf(hspn, "本");
    if (benIndex >= 0) {
        CHECK(woodIndex < benIndex, "完整匹配 木 应排在前缀匹配 本 之前");
    }

    // 无匹配。
    CHECK(index.query("hhzznn").empty(), "不存在的笔画组合应无候选");
}

/** 测试候选数量上限。 */
void testLimit(const umode::DataIndex &index) {
    const auto ten = index.query("h", 10);
    CHECK(ten.size() == 10, "limit=10 应截断到 10 个候选");
    CHECK(index.query("h", 0).empty(), "limit=0 应返回空");
    const auto many = index.query("h", 10000);
    CHECK(many.size() <= umode::kDefaultCandidateLimit, "候选数应受上限约束");
    CHECK(index.query("hs", 3).size() == 3, "hs limit=3 应返回 3 个候选");
}

} // namespace

int main(int argc, char **argv) {
    std::string dataDir;
    if (argc > 1) {
        dataDir = argv[1];
    } else if (const char *env = std::getenv("UMODE_DATA_DIR")) {
        dataDir = env;
    } else {
#ifdef UMODE_COMPILE_TIME_DATA_DIR
        dataDir = UMODE_COMPILE_TIME_DATA_DIR;
#else
        dataDir = "data";
#endif
    }

    testClassify();
    testMissingData();

    umode::DataIndex index;
    std::string error;
    if (!index.load(dataDir, &error)) {
        std::cerr << "无法加载数据目录 " << dataDir << ": " << error << std::endl;
        return 2;
    }
    CHECK(index.loaded(), "加载成功后 loaded() 应为 true");
    CHECK(index.componentKeyCount() > 100000, "拆字键数量应大于 10 万");
    CHECK(index.strokeKeyCount() > 25000, "笔画键数量应大于 2.5 万");
    CHECK(index.rankCount() > 80000, "排名条目应大于 8 万");

    testComponent(index);
    testStroke(index);
    testLimit(index);

    if (g_failures > 0) {
        std::cerr << g_failures << " 项测试失败" << std::endl;
        return 1;
    }
    std::cout << "test_lookup: 全部通过（拆字键 " << index.componentKeyCount()
              << "，笔画键 " << index.strokeKeyCount() << "，排名 " << index.rankCount()
              << "）" << std::endl;
    return 0;
}
