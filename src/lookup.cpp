/*
 * fcitx5-umode 查询核心实现
 *
 * 数据文件格式与匹配规则见 lookup.h 头部说明。实现要点：
 *   - 用二分查找定位前缀区间 [lower_bound(query), lower_bound(query + '\x7f'))
 *   - 精确匹配组先输出；前缀组按全局 rank 升序合并，重复汉字只保留一次
 *   - UTF-8 解码/编码手写实现，避免查询模块引入 fcitx 依赖，便于单测
 */

#include "lookup.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <functional>
#include <unordered_set>

namespace umode {

namespace {

/** 从 UTF-8 字节流解码一个码点；无效字节返回 0 并前进 1 字节（数据由脚本生成，正常不会出现）。 */
uint32_t decodeUtf8(const char *&ptr, const char *end) {
    if (ptr >= end) {
        return 0;
    }
    const auto *bytes = reinterpret_cast<const unsigned char *>(ptr);
    const unsigned char first = bytes[0];
    uint32_t cp = 0;
    size_t length = 1;
    if (first < 0x80) {
        cp = first;
        length = 1;
    } else if ((first & 0xE0) == 0xC0) {
        cp = first & 0x1F;
        length = 2;
    } else if ((first & 0xF0) == 0xE0) {
        cp = first & 0x0F;
        length = 3;
    } else if ((first & 0xF8) == 0xF0) {
        cp = first & 0x07;
        length = 4;
    } else {
        ++ptr;
        return 0;
    }
    if (ptr + length > end) {
        ptr = end;
        return 0;
    }
    for (size_t i = 1; i < length; ++i) {
        const unsigned char cont = bytes[i];
        if ((cont & 0xC0) != 0x80) {
            ++ptr;
            return 0;
        }
        cp = (cp << 6) | (cont & 0x3F);
    }
    ptr += length;
    return cp;
}

/** 把码点编码为 UTF-8 并追加到字符串。 */
void appendUtf8(uint32_t cp, std::string &out) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

/** 把一行 UTF-8 汉字串解码为码点列表（跳过非法字节）。 */
std::vector<uint32_t> decodeChars(const std::string &text) {
    std::vector<uint32_t> result;
    const char *ptr = text.data();
    const char *end = ptr + text.size();
    while (ptr < end) {
        const uint32_t cp = decodeUtf8(ptr, end);
        if (cp != 0) {
            result.push_back(cp);
        }
    }
    return result;
}

/** 读取 TSV 数据文件的行：跳过空行与 '#' 注释行，按第一个 '\t' 拆成两列。 */
bool readTsvFile(const std::string &path,
                 const std::function<bool(const std::string &, const std::string &)> &onRow) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') {
            line.pop_back();
        }
        if (line.empty() || line[0] == '#') {
            continue;
        }
        const auto tab = line.find('\t');
        if (tab == std::string::npos) {
            continue;
        }
        if (!onRow(line.substr(0, tab), line.substr(tab + 1))) {
            return false;
        }
    }
    return true;
}

/** 读取索引文件并按 key 升序排序；文件缺失返回 false。 */
bool loadIndexFile(const std::string &path, std::vector<DataIndex::Entry> &entries) {
    entries.clear();
    std::vector<DataIndex::Entry> loaded;
    const bool ok = readTsvFile(path, [&loaded](const std::string &key, const std::string &chars) {
        if (key.empty()) {
            return true;
        }
        loaded.push_back({key, chars});
        return true;
    });
    if (!ok) {
        return false;
    }
    // 生成脚本已保证按 key 排序，这里再排序一次以防数据被手工改动，二分查找必须有序。
    std::sort(loaded.begin(), loaded.end(), [](const auto &lhs, const auto &rhs) {
        return lhs.key < rhs.key;
    });
    entries = std::move(loaded);
    return true;
}

/** 二分查找第一个 key >= target 的位置。 */
template <typename Entries>
auto lowerBoundEntry(const Entries &entries, const std::string &target) {
    return std::lower_bound(entries.begin(), entries.end(), target,
                            [](const auto &entry, const std::string &value) {
                                return entry.key < value;
                            });
}

} // namespace

std::string stripSeparators(const std::string &rawBuffer) {
    std::string query;
    query.reserve(rawBuffer.size());
    for (const char ch : rawBuffer) {
        if (ch != '\'') {
            query.push_back(ch);
        }
    }
    return query;
}

QueryMode classifyQuery(const std::string &query) {
    if (query.empty()) {
        return QueryMode::None;
    }
    bool allStroke = true;
    for (const char ch : query) {
        if (ch < 'a' || ch > 'z') {
            // 缓冲区只应出现小写字母与分隔符；出现其它字符时不会有合法匹配。
            return QueryMode::None;
        }
        if (ch != 'h' && ch != 's' && ch != 'p' && ch != 'n' && ch != 'z') {
            allStroke = false;
        }
    }
    return allStroke ? QueryMode::Stroke : QueryMode::Component;
}

bool DataIndex::load(const std::string &dataDir, std::string *error) {
    loaded_ = false;
    componentKeys_.clear();
    strokeKeys_.clear();
    ranks_.clear();

    const std::string base = dataDir.empty() ? std::string() : (dataDir + "/");
    const std::string ranksPath = base + "ranks.tsv";
    const std::string chaiziPath = base + "chaizi.tsv";
    const std::string strokesPath = base + "strokes.tsv";

    // 基准目录不存在或文件缺失时给出明确错误，方便用户在安装/升级后排查。
    if (!readTsvFile(ranksPath, [this](const std::string &charText, const std::string &rankText) {
            const auto chars = decodeChars(charText);
            if (chars.size() != 1) {
                return true;
            }
            try {
                ranks_[chars[0]] = std::stoi(rankText);
            } catch (...) {
                // 忽略格式异常行，数据由生成脚本产出，正常不会出现。
            }
            return true;
        })) {
        if (error) {
            *error = "failed to open " + ranksPath;
        }
        return false;
    }
    if (!loadIndexFile(chaiziPath, componentKeys_)) {
        if (error) {
            *error = "failed to open " + chaiziPath;
        }
        ranks_.clear();
        return false;
    }
    if (!loadIndexFile(strokesPath, strokeKeys_)) {
        if (error) {
            *error = "failed to open " + strokesPath;
        }
        componentKeys_.clear();
        ranks_.clear();
        return false;
    }
    if (ranks_.empty() || (componentKeys_.empty() && strokeKeys_.empty())) {
        if (error) {
            *error = "data files under " + dataDir + " are empty";
        }
        componentKeys_.clear();
        strokeKeys_.clear();
        ranks_.clear();
        return false;
    }
    loaded_ = true;
    return true;
}

std::vector<std::string> DataIndex::queryEntries(const std::vector<Entry> &entries,
                                                  const std::string &query,
                                                  size_t limit) const {
    std::vector<std::string> result;
    if (query.empty() || limit == 0 || entries.empty()) {
        return result;
    }

    const auto exactIt = lowerBoundEntry(entries, query);
    const bool hasExact = exactIt != entries.end() && exactIt->key == query;

    std::vector<uint32_t> exactChars;
    std::unordered_set<uint32_t> seen;
    if (hasExact) {
        exactChars = decodeChars(exactIt->chars);
        for (const uint32_t cp : exactChars) {
            if (result.size() >= limit) {
                return result;
            }
            seen.insert(cp);
            appendUtf8(cp, result.emplace_back());
        }
    }
    if (result.size() >= limit) {
        return result;
    }

    // 前缀区间：所有以 query 开头的键；keys 仅含小写 ASCII 字母，
    // 所以 query + '\x7f' 是所有以 query 开头的键的下一个上界。
    std::string upper = query;
    upper.push_back('\x7f');
    const auto begin = lowerBoundEntry(entries, query);
    const auto end = lowerBoundEntry(entries, upper);

    // 合并前缀候选：同一个字可能出现在多个键下（拆字允许多种拆法），按 rank 去重排序。
    std::vector<std::pair<int, uint32_t>> pool;
    std::unordered_set<uint32_t> poolSeen;
    for (auto it = begin; it != end; ++it) {
        if (it->key == query) {
            continue;
        }
        const char *ptr = it->chars.data();
        const char *charsEnd = ptr + it->chars.size();
        while (ptr < charsEnd) {
            const uint32_t cp = decodeUtf8(ptr, charsEnd);
            if (cp == 0 || seen.count(cp) != 0 || !poolSeen.insert(cp).second) {
                continue;
            }
            const auto rankIt = ranks_.find(cp);
            const int rank = rankIt == ranks_.end() ? 0x7fffffff : rankIt->second;
            pool.emplace_back(rank, cp);
        }
    }
    std::sort(pool.begin(), pool.end(), [](const auto &lhs, const auto &rhs) {
        if (lhs.first != rhs.first) {
            return lhs.first < rhs.first;
        }
        return lhs.second < rhs.second;
    });
    for (const auto &[rank, cp] : pool) {
        (void)rank;
        if (result.size() >= limit) {
            break;
        }
        appendUtf8(cp, result.emplace_back());
    }
    return result;
}

std::vector<std::string> DataIndex::query(const std::string &rawBuffer, size_t limit) const {
    if (!loaded_) {
        return {};
    }
    // 全局候选上限：无论调用方传多大，都不超过 kDefaultCandidateLimit。
    limit = std::min(limit, kDefaultCandidateLimit);
    const std::string query = stripSeparators(rawBuffer);
    switch (classifyQuery(query)) {
    case QueryMode::Stroke:
        return queryEntries(strokeKeys_, query, limit);
    case QueryMode::Component:
        return queryEntries(componentKeys_, query, limit);
    case QueryMode::None:
        break;
    }
    return {};
}

} // namespace umode
