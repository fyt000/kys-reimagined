#pragma once

#include "FighterCalibration.h"
#include "UiTypes.h"
#include <filesystem>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <utility>

namespace KysChess
{
std::map<int, int> readFighterAliases(const std::filesystem::path& catalog);

// Authoring coordinates stay in the original sheet, independent of runtime
// atlas trimming and the scaled, root-relative positions used in combat.
struct FighterMarks
{
    UiPoint root, pick;
    std::vector<UiPoint> feet;
    UiRect shadow;
    bool operator==(const FighterMarks&) const = default;
    bool valid() const;
    FighterPose resolve(float scale) const;
};

// An authored range contains identical marks. One pair is enough to undo
// the entire gesture even when it changes several held frames.
struct FighterEdit
{
    int index{}, first{}, last{};
    FighterMarks before, after;
    float oldScale{}, newScale{};
    bool isScale() const { return oldScale != newScale; }
};

class FighterDocument
{
public:
    explicit FighterDocument(std::filesystem::path path, int frameCount, std::vector<int> pairs = {});
    const FighterMarks& marks(int index) const { return current_.frames.at(index); }
    const FighterMarks& savedMarks(int index) const { return saved_.frames.at(index); }
    float scale() const { return current_.scale; }
    float savedScale() const { return saved_.scale; }
    bool dirty() const { return current_ != saved_; }
    std::optional<int> repeatedFrame(int index) const;
    std::pair<int, int> range(int index) const;
    void change(int index, FighterMarks marks, bool wholeRange);
    void resize(float scale, int index);
    static constexpr int HistoryLimit = 128;
    std::span<const FighterEdit> edits() const { return edits_; }
    int cursor() const { return cursor_; }
    std::optional<int> savedCursor() const { return savedCursor_; }
    bool canUndo() const { return cursor_ > 0; }
    bool canRedo() const { return cursor_ < int(edits_.size()); }
    int jump(int step);
    int undo();
    int redo();
    void save();
    bool matchesSource(const FighterDocument& other) const { return source_ == other.source_; }

private:
    struct Sheet
    {
        float scale{};
        std::vector<FighterMarks> frames;
        bool operator==(const Sheet&) const = default;
    };
    std::filesystem::path path_;
    std::string source_;
    Sheet current_, saved_;
    std::vector<int> groups_;
    std::vector<int> pairs_;
    int repeatAfter_{};
    std::vector<FighterEdit> edits_;
    int cursor_{};
    std::optional<int> savedCursor_ = 0;
    void record(FighterEdit edit);
    void apply(const FighterEdit& edit, bool forward);
    std::string serialize() const;
};
}
