#include "FighterDocument.h"

#include <yaml-cpp/yaml.h>
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cmath>
#include <format>
#include <fstream>

namespace KysChess
{
namespace
{
std::string readSource(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("無法讀取校準檔");
    return {std::istreambuf_iterator<char>(file), {}};
}

UiPoint point(const YAML::Node& pair)
{
    const auto xy = pair.as<std::array<float, 2>>();
    return {xy[0], xy[1]};
}

std::string pairText(UiPoint p)
{
    return std::format("[{},{}]", p.x, p.y);
}
}

std::map<int, int> readFighterAliases(const std::filesystem::path& catalog)
{
    return YAML::Load(readSource(catalog))["aliases"].as<std::map<int, int>>();
}

bool FighterMarks::valid() const
{
    auto finite = [](UiPoint p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    if (!finite(root) || !finite(pick) || feet.size() > 2 || !std::ranges::all_of(feet, finite)) return false;
    if (feet.size() == 2 && (feet[0].y < feet[1].y || feet[0].x == feet[1].x)) return false;
    if (shadow == UiRect{}) return true;
    return shadow.w > 0 && shadow.h > 0 && std::ranges::all_of(feet, [&](UiPoint p) {
        return p.x >= shadow.x && p.x <= float(shadow.x) + shadow.w
            && p.y >= shadow.y && p.y <= float(shadow.y) + shadow.h;
    });
}

FighterPose FighterMarks::resolve(float scale) const
{
    FighterPose pose{scale, {root.x, root.y}, {pick.x, pick.y}, int(feet.size())};
    for (size_t i = 0; i < feet.size(); ++i) pose.feet[i] = pose.local({feet[i].x, feet[i].y});
    pose.shadow = {shadow.x, shadow.y, shadow.w, shadow.h};
    return pose;
}

FighterDocument::FighterDocument(std::filesystem::path path, int frameCount, std::vector<int> pairs)
    : path_(std::move(path)), source_(readSource(path_)), groups_(frameCount, -1), pairs_(std::move(pairs))
{
    assert(pairs_.empty() || int(pairs_.size()) == frameCount);
    const auto data = YAML::Load(source_);
    current_.scale = data["scale"].as<float>();
    if (data["repeatAfter"])
    {
        repeatAfter_ = data["repeatAfter"].as<int>();
        if (repeatAfter_ <= 0 || repeatAfter_ % 4 || frameCount % 2 || repeatAfter_ != frameCount / 2)
            throw std::runtime_error("重複動作的影格數量不同");
        const int half = repeatAfter_ / 2;
        for (int i = 0; i < int(pairs_.size()); ++i)
            if (pairs_[i] != (i % repeatAfter_ < half ? i + half : i - half))
                throw std::runtime_error("重複動作的鏡像影格不一致");
    }
    if (!std::isfinite(current_.scale) || current_.scale <= 0 || !data["poses"].IsSequence()
        || data.size() != 2 + size_t(repeatAfter_ != 0))
        throw std::runtime_error("校準比例或格式錯誤");
    current_.frames.resize(frameCount);
    for (const auto& pose : data["poses"])
    {
        const auto [first, last] = pose["frames"].as<std::array<int, 2>>();
        FighterMarks marks;
        marks.root = point(pose["root"]);
        if (pose["pick"]) marks.pick = point(pose["pick"]);
        if (pose["shadow"])
        {
            const auto [x, y, w, h] = pose["shadow"].as<std::array<int, 4>>();
            if (w <= 0 || h <= 0) throw std::runtime_error("投影範圍錯誤");
            marks.shadow = {x, y, w, h};
        }
        if (!pose["feet"].IsSequence() || pose.size() != 3 + size_t(!!pose["pick"]) + size_t(!!pose["shadow"]))
            throw std::runtime_error("無法辨識校準欄位");
        for (const auto& foot : pose["feet"]) marks.feet.push_back(point(foot));
        if (first < 0 || last < first || last >= (repeatAfter_ ? repeatAfter_ : frameCount) || !marks.valid())
            throw std::runtime_error("校準座標或影格範圍錯誤");
        for (int i = first; i <= last; ++i)
        {
            if (groups_[i] >= 0) throw std::runtime_error("影格重複");
            groups_[i] = first;
            current_.frames[i] = marks;
            if (!pairs_.empty())
            {
                if (pairs_[i] < i) throw std::runtime_error("鏡像影格不可重複校準");
                groups_[pairs_[i]] = pairs_[first];
                current_.frames[pairs_[i]] = mirrorFighterPose(marks);
            }
        }
    }
    if (repeatAfter_)
    {
        for (int i = 0; i < repeatAfter_; ++i)
        {
            groups_[i + repeatAfter_] = groups_[i] + repeatAfter_;
            current_.frames[i + repeatAfter_] = current_.frames[i];
        }
    }
    if (std::ranges::contains(groups_, -1)) throw std::runtime_error("校準檔缺少影格");
    saved_ = current_;
}

std::optional<int> FighterDocument::repeatedFrame(int index) const
{
    if (!repeatAfter_) return std::nullopt;
    return index < repeatAfter_ ? index + repeatAfter_ : index - repeatAfter_;
}

std::pair<int, int> FighterDocument::range(int index) const
{
    // Keep authored divisions even when neighboring poses happen to match.
    auto same = [&](int i) { return groups_[i] == groups_[index] && marks(i) == marks(index); };
    int first = index, last = index;
    while (first > 0 && same(first - 1)) --first;
    while (last + 1 < int(groups_.size()) && same(last + 1)) ++last;
    return {first, last};
}

void FighterDocument::record(FighterEdit edit)
{
    if (savedCursor_ && *savedCursor_ > cursor_) savedCursor_.reset();
    edits_.resize(cursor_);
    if (cursor_ == HistoryLimit)
    {
        edits_.erase(edits_.begin());
        --cursor_;
        if (savedCursor_ && --*savedCursor_ < 0) savedCursor_.reset();
    }
    edits_.push_back(std::move(edit));
    redo();
}

void FighterDocument::change(int index, FighterMarks next, bool wholeRange)
{
    if (marks(index) == next) return;
    if (!next.valid()) throw std::invalid_argument("請分開兩腳並將落點留在投影範圍內");
    auto [first, last] = wholeRange ? range(index) : std::pair{index, index};
    record({index, first, last, marks(index), std::move(next)});
}

void FighterDocument::resize(float scale, int index)
{
    if (scale == current_.scale) return;
    if (!std::isfinite(scale) || scale <= 0) throw std::invalid_argument("校準比例錯誤");
    record({.index = index, .oldScale = current_.scale, .newScale = scale});
}

void FighterDocument::apply(const FighterEdit& edit, bool forward)
{
    if (edit.isScale()) current_.scale = forward ? edit.newScale : edit.oldScale;
    else
    {
        const auto& m = forward ? edit.after : edit.before;
        const int count = edit.last - edit.first + 1;
        const auto set = [&](int first) {
            std::fill_n(current_.frames.begin() + first, count, m);
            if (!pairs_.empty()) std::fill_n(current_.frames.begin() + pairs_[first], count, mirrorFighterPose(m));
        };
        set(edit.first);
        if (const auto repeat = repeatedFrame(edit.first)) set(*repeat);
    }
}

int FighterDocument::undo()
{
    assert(canUndo());
    const auto& edit = edits_[--cursor_];
    apply(edit, false);
    return edit.index;
}

int FighterDocument::redo()
{
    assert(canRedo());
    const auto& edit = edits_[cursor_++];
    apply(edit, true);
    return edit.index;
}

int FighterDocument::jump(int step)
{
    assert(!edits_.empty() && step >= 0 && step <= int(edits_.size()));
    while (cursor_ > step) undo();
    while (cursor_ < step) redo();
    return edits_[std::max(step - 1, 0)].index;
}

std::string FighterDocument::serialize() const
{
    auto text = std::format("{{\n  \"scale\": {},\n", scale());
    if (repeatAfter_) text += std::format("  \"repeatAfter\": {},\n", repeatAfter_);
    text += "  \"poses\": [\n";
    const int count = repeatAfter_ ? repeatAfter_ : int(current_.frames.size());
    for (int i = 0; i < count;)
    {
        const auto [first, last] = range(i);
        if (!pairs_.empty() && pairs_[i] < i)
        {
            i = last + 1;
            continue;
        }
        const auto& m = marks(i);
        if (i) text += ",\n";
        text += std::format("    {{\"frames\": [{},{}], \"root\": {}, \"feet\": [", first, last, pairText(m.root));
        if (!m.feet.empty()) text += pairText(m.feet[0]);
        if (m.feet.size() == 2) text += "," + pairText(m.feet[1]);
        text += "]";
        if (m.pick != UiPoint{}) text += ", \"pick\": " + pairText(m.pick);
        if (m.shadow.w)
        {
            const auto [x, y, w, h] = m.shadow;
            text += std::format(", \"shadow\": [{},{},{},{}]", x, y, w, h);
        }
        text += "}";
        i = last + 1;
    }
    return text + "\n  ]\n}\n";
}

void FighterDocument::save()
{
    if (!dirty()) return;
    auto text = serialize();
    if (source_.contains("\r\n"))
        for (size_t pos{}; (pos = text.find('\n', pos)) != std::string::npos; pos += 2)
            text.insert(pos, "\r");

    auto temp = path_;
    temp += std::format(".{}.tmp", std::chrono::steady_clock::now().time_since_epoch().count());
    try
    {
        std::ofstream out(temp, std::ios::binary);
        out << text;
        out.close();
        if (!out) throw std::runtime_error("無法寫入校準檔");
        if (readSource(path_) != source_) throw std::runtime_error("檔案已在外部變更，請重新開啟");
        std::filesystem::rename(temp, path_);
    }
    catch (...)
    {
        std::error_code ignored;
        std::filesystem::remove(temp, ignored);
        throw;
    }
    source_ = std::move(text);
    saved_ = current_;
    savedCursor_ = cursor_;
}
}
