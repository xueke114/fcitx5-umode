/*
 * fcitx5-umode 查询核心（纯 C++，不依赖 fcitx UI）
 *
 * 职责：
 *   - 加载 scripts/gen_data.py 生成的 chaizi.tsv / strokes.tsv / ranks.tsv
 *   - 把 U 模式缓冲区（可能带分隔符 '）转换成候选汉字列表
 *
 * 匹配规则（docs/plan/2026-12-25-umode-plan.md §4.3）：
 *   - 去掉分隔符 ''' 得到 query；query 为空则无候选
 *   - query 全部由 h/s/p/n/z 组成 -> 笔画模式；否则 -> 拆字模式
 *   - 精确匹配（完整键相等 / 总笔画数等于输入长度）排在前面，
 *     其后是按全局 rank 排序的前缀匹配；去重并截断到 limit
 *
 * 不直观约束：
 *   - 笔画模式只接受 h/s/p/n/z 五个字母：合法拼音音节必然含元音，因此纯 hspnz
 *     序列不会与拆字歧义（这是把两种输入合在 u 模式下的前提）。
 *   - 笔画键按总笔画数自然决定长度，精确匹配组 = key 完全相等。
 */

#ifndef FCITX5_UMODE_LOOKUP_H_
#define FCITX5_UMODE_LOOKUP_H_

#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace umode {

/** 查询模式：None 表示去掉分隔符后为空或查询非法（无候选）。 */
enum class QueryMode { None, Component, Stroke };

/** 运行时数据的默认候选上限（插件与查询核心共用此上限）。 */
constexpr size_t kDefaultCandidateLimit = 500;

/** 去掉拆字分隔符 '（仅用于查询，界面预编辑仍显示用户原始输入）。 */
std::string stripSeparators(const std::string &rawBuffer);

/** 根据去掉分隔符后的 query 判定模式。 */
QueryMode classifyQuery(const std::string &query);

/**
 * 数据索引：加载一次后常驻内存，查询线程安全（只读）。
 *
 * 数据文件为 UTF-8 TSV：
 *   chaizi.tsv / strokes.tsv: key<TAB>按 rank 排序的候选汉字连续拼接
 *   ranks.tsv: 汉字<TAB>rank（越小越优先）
 */
class DataIndex {
public:
    /**
     * 从目录加载三份数据文件。
     *
     * @param dataDir 包含 chaizi.tsv / strokes.tsv / ranks.tsv 的目录
     * @param error   失败时写入可读错误原因（可为空）
     * @return 全部加载成功返回 true；失败返回 false 且对象保持未加载状态
     */
    bool load(const std::string &dataDir, std::string *error = nullptr);

    /** 是否已成功加载数据。 */
    bool loaded() const { return loaded_; }

    /**
     * 查询候选。
     *
     * @param rawBuffer 用户在 u 之后输入的原始缓冲（可含 '）
     * @param limit     最多返回多少个候选；0 表示无候选
     * @return 按优先级排序的 UTF-8 单字候选列表
     */
    std::vector<std::string> query(const std::string &rawBuffer,
                                   size_t limit = kDefaultCandidateLimit) const;

    /** 已加载的拆字键数量（统计/测试用）。 */
    size_t componentKeyCount() const { return componentKeys_.size(); }
    /** 已加载的笔画键数量（统计/测试用）。 */
    size_t strokeKeyCount() const { return strokeKeys_.size(); }
    /** 已加载的排名条目数量（统计/测试用）。 */
    size_t rankCount() const { return ranks_.size(); }

    /** 一条索引记录：ASCII 键 + 按 rank 排好序的候选汉字（UTF-8 拼接）。 */
    struct Entry {
        std::string key;
        std::string chars;
    };

private:
    /**
     * 在按 key 升序排列的索引中查询：精确匹配在前，前缀匹配按 rank 合并排序。
     *
     * @param entries 已按 key 升序排列的索引
     * @param query   去掉分隔符后的查询串（非空、仅 a-z）
     * @param limit   候选上限
     * @return 排序后的候选汉字列表
     */
    std::vector<std::string> queryEntries(const std::vector<Entry> &entries,
                                          const std::string &query,
                                          size_t limit) const;

    std::vector<Entry> componentKeys_;
    std::vector<Entry> strokeKeys_;
    std::unordered_map<uint32_t, int> ranks_;
    bool loaded_ = false;
};

} // namespace umode

#endif // FCITX5_UMODE_LOOKUP_H_
