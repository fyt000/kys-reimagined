#pragma once

#include "FighterCalibration.h"
#include "UiTypes.h"
#include <filesystem>
#include <optional>
#include <string>
#include <utility>

namespace KysChess
{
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

class FighterDocument
{
public:
    explicit FighterDocument(std::filesystem::path path, int frameCount);
    const FighterMarks& marks(int index) const { return current_.frames.at(index); }
    const FighterMarks& savedMarks(int index) const { return saved_.frames.at(index); }
    float scale() const { return current_.scale; }
    float savedScale() const { return saved_.scale; }
    bool dirty() const { return current_ != saved_; }
    std::pair<int, int> range(int index) const;
    void change(int index, FighterMarks marks, bool wholeRange);
    void resize(float scale, int index);
    bool canUndo() const { return !undo_.empty(); }
    bool canRedo() const { return !redo_.empty(); }
    int undo();
    int redo();
    void save();

private:
    struct Sheet
    {
        float scale{};
        std::vector<FighterMarks> frames;
        bool operator==(const Sheet&) const = default;
    };
    struct Edit { int index; Sheet sheet; };
    std::filesystem::path path_;
    std::string source_;
    Sheet current_, saved_;
    std::vector<int> groups_;
    std::vector<Edit> undo_, redo_;
    void remember(int index);
    int restore(std::vector<Edit>& from, std::vector<Edit>& to);
    std::string serialize() const;
};
}
