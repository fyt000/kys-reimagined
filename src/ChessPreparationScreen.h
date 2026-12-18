#ifndef KYS_SRC_CHESS_PREPARATION_SCREEN_H
#define KYS_SRC_CHESS_PREPARATION_SCREEN_H

#include "UiScreen.h"

#include "ChessCharacterPresentation.h"
#include "ChessGameSession.h"
#include "ChessGlossaryUi.h"
#include "ChessMenuFormatting.h"
#include "ChessPreparationModel.h"
#include "ChessUiCommon.h"
#include "UIRenderer.h"
#include "UiControls.h"
#include "UiRegion.h"

#include <ranges>
#include <string>

namespace KysChess
{

struct ChessCharacterEntry;

class ChessGuiSessionAdapter;

struct ChessPreparationButtonOptions
{
    enum class Treatment
    {
        Quiet,
        Surface,
        Action,
        Primary
    };

    std::string tooltip;
    bool enabled = true;
    bool selected{ };
    Treatment treatment = Treatment::Quiet;
    Color color = ChessUiStyle::ink;
    std::optional<ChessUiStyle::Icon> icon;
    int iconSize = 36;
    bool touchConfirmation{};
    std::string confirmationLabel;
};

class ChessPreparationScreen : public UiScreen<int>
{
public:
    explicit ChessPreparationScreen(const ChessGameSession& session, ChessGuiSessionAdapter& controller);
    void onAccepted(const ChessAction& action);

private:
    void layout() override;
    void draw() override;
    void drawTopmostOverlay() override;
    bool onNavigate(UiNavigation navigation) override;
    PointerResult onPointerEvent(const PointerEvent& event) override;
    void clearPointerInteraction();

    void dismiss();
    enum class View { Piece, Equipment, Economy, Level, Talent, Neigongs, Neigong };
    using Icon = ChessUiStyle::Icon;
    using Treatment = ChessPreparationButtonOptions::Treatment;

    struct Page
    {
        View view = View::Piece;
        ChessPreparationSelection selection;
        ChessCharacterInspectorState character;
        int index{};
        int equipmentId = -1;
        int equipmentType{};
        int neigongId = -1;
        std::string focus;
    };

    struct AvatarSource
    {
        enum class Kind { Shop, Bench, Lineup };
        Kind kind;
        int id;
        int headId;
    };

    struct AvatarDrag
    {
        AvatarSource source;
        UiPoint start;
        UiPoint position;
        bool active{ };
        bool insidePresent{ };
    };

    struct AvatarDrop
    {
        enum class Kind { Bench, Lineup, Reorder };
        Kind kind;
        UiRect frame;
        int slot{ };
    };

    struct Control : UiRegion
    {
        explicit Control(ChessPreparationScreen& screen) : screen(screen) { }

        ChessPreparationScreen& screen;
        std::string key;
        ChessPreparationButtonOptions options;
        UiAction shortcut;
        int equipmentId = -1;
        bool tooltipBelow{ };
        std::vector<PanelTextSourceRow> tooltipRows;
        std::optional<ChessInfoCardContent> infoCard;
        std::optional<std::string> label;
        std::optional<AvatarSource> avatarSource;
        UIRenderer::Drawing content;
        std::optional<Color> attention;
        int attentionThickness = 3;

        PointerResult onPointerEvent(const PointerEvent& event) override;
        void draw() override;
        void bindPreview();
    };

    auto controls() const
    {
        return controls_->children()
            | std::views::transform([](const auto& child) -> Control&
                {
                    return static_cast<Control&>(*child);
                });
    }

    Control& addControl(UiFocusGroup& parent, std::string key, UiRect frame, UiAction action,
        ChessPreparationButtonOptions options = {});
    Control* findControl(const std::string& key) const;
    UiFocusGroup* controls_{ };
    struct Cards;
    struct Guide;
    Guide* guide_{ };
    UIRenderer::Drawing content_;

    const ChessGameSession& session_;
    ChessGuiSessionAdapter &controller_;
    ChessGameplayObservation observation_;
    Page page_;
    std::vector<Page> history_;

    struct PieceCard
    {
        ChessSessionPiece piece;
        UiRect frame{ };
        bool compact{ };
    };

    ChessPreparationRosterOrder rosterOrder_;
    std::vector<PieceCard> pieceCards_;
    struct ShopCard
    {
        UiRect frame;
        Color tier;
        ChessMenuOutlineStyle emphasis;
        bool banned{ };
    };
    std::vector<ShopCard> shopCards_;
    std::map<int, ChessPreparationCardMotion> cardMotions_;
    struct EquipmentPopover;
    EquipmentPopover* equipmentPopover_{ };
    UiRegion* popoverShield_{ };
    int dismissedPopoverId_ = -1;
    UiRect team_{ };
    UiRect bench_{ };
    UiRect shop_{ };
    UiRect inspector_{ };
    UiRect footer_{ };
    UiRect lineupDropArea_{ };
    UiRect benchDropArea_{ };
    std::vector<UiRect> lineupSlots_;
    std::optional<AvatarDrag> avatarDrag_;
    bool touchInput_{ };
    ChessPreparationConfirmation confirmation_;
    UiLongPress previewPress_;
    UiClickSequence clicks_;
    std::string notice_;
    UiRect noticeAnchor_{ };
    double noticeUntil_{ };
    std::vector<int> arrivalIds_;
    double arrivalUntil_{ };
    bool arrivalMerged_{ };

    struct LuckFeedback
    {
        int instanceId{ };
        int stacks{ };
        double until{ };
    };

    std::vector<LuckFeedback> luckFeedback_;
    bool singleClickMovement_{ };
    int guideStep_ = -1;
    bool benchNames_ = false;
    int benchPage_{ };
    int replacementIncomingId_ = -1;
    int shopPage_{ };

    void rebuild(std::string focus = { });
    void header();
    void stageSummary(UiRect frame);
    UiAction comboAction(int comboId = -1);
    void roster();
    void shop();
    void inspector();
    void pieceInspector();
    void equipmentInspector();
    void informationInspector();
    void neigongInspector();
    void footer();
    void guide();
    void finishGuide();
    bool guideAllows(const std::string& key) const;
    UiAction openPage(View view, int neigongId = -1);
    void navigate(Page next);
    void back();
    void inspect(ChessPreparationSelection selection);
    using Controller = ChessGuiSessionAdapter;
    template<class T> UiAction menu(UiTask<T> (Controller::*open)(UiFlow&));
    UiTask<void> train(UiFlow ui, int instanceId);
    PointerResult dragAvatar(const PointerEvent& event, AvatarSource source);
    std::optional<AvatarDrop> avatarDropAt(const AvatarDrag& drag) const;
    void dropAvatar(UiFlow& ui, AvatarSource source, const AvatarDrop& drop);
    void drawAvatarDrag();
    UiAction command(ChessAction action, std::string message = {});
    void requestAction(UiFlow& ui, const ChessAction& action, const std::string& message);
    void buy(UiFlow& ui, int slot, ChessPurchaseDestination destination = ChessPurchaseDestination::Automatic);
    void movePiece(UiFlow& ui, int id);
    UiAction equip(int equipmentId);
    std::string focusKey();

    Control& button(std::string key, UiRect frame, std::string text, UiAction action, ChessPreparationButtonOptions options = { });
    Control& button(UiFocusGroup& parent, std::string key, UiRect frame, std::string text, UiAction action,
        ChessPreparationButtonOptions options = { });
    void panel(UiRect frame);
    void text(std::string value, int x, int y, int size = 18,
        Color color = { 236, 232, 214, 255 }, int width = 0, int lines = 1);
    void image(std::string group, int id, UiRect frame);
    void icon(Icon icon, UiRect frame, Color color = { 221, 200, 141, 255 });
    void pieceCard(const ChessSessionPiece& piece, UiRect frame, bool compact);
    void drawPieceCard(const PieceCard& card, UiRect frame);
    std::vector<std::pair<int, UiRect>> pieceEquipmentFrames(const PieceCard& card, UiRect frame) const;
    std::map<int, UiRect> cardFrames() const;
    void animateCardsFrom(const std::map<int, UiRect>& previous);
    void pager(UiRect frame, int pages, std::string caption = {});
    void prose(const std::vector<PanelTextSourceRow>& rows, UiRect frame);
    void previewControl(const std::string& key);
    void clearPreview();
    void showTooltip(const Control& control);

    struct Tooltip
    {
        UiRect frame;
        PanelTextLayout layout;
        std::optional<ChessInfoCardContent> card;
    };

    std::optional<Tooltip> tooltip_;
    std::vector<ChessTermTarget> glossaryTargets_;
    void addGlossary(std::span<const ChessTermMark> marks, const std::string& key);
    void pinEquipment(int equipmentId);
    void drawActionFeedback();
    void dismissEquipmentPopover();
};
}    // namespace KysChess

#endif // KYS_SRC_CHESS_PREPARATION_SCREEN_H
