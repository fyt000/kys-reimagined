#pragma once

#include "UiScreen.h"

class Talk final : public UiScreen<>
{
public:
    Talk(const std::string& text, int headId);

private:
    void draw() override;

    static constexpr int linesPerPage = 4;
    std::vector<std::string> lines_;
    int headId_;
    int first_{};
};
