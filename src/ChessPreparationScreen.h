#ifndef KYS_SRC_CHESS_PREPARATION_SCREEN_H
#define KYS_SRC_CHESS_PREPARATION_SCREEN_H

#include "UiScreen.h"

#include "ChessCharacterUi.h"
#include "ChessGameSession.h"
#include "ChessGlossaryUi.h"
#include "ChessMenuFormatting.h"
#include "ChessPreparationModel.h"
#include "ChessUiCommon.h"
#include "SystemSettings.h"
#include "UIRenderer.h"
#include "UiControls.h"
#include "UiRegion.h"

#include <string>
#include <string_view>
#include <unordered_map>

namespace KysChess
{

class ChessGuiSessionAdapter;
struct ChessShopSlotAnalysis;

struct ChessPreparationButtonOptions
{
    enum class Treatment
    {
        Quiet,
        Surface,
        Action,
        Warning,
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
    std::string blockedReason;
};

class ChessPreparationScreen : public UiScreen<int>
{
public:
    explicit ChessPreparationScreen(const ChessGameSession& session, ChessGuiSessionAdapter& controller,
        const SystemSettingsData& preferences = SystemSettings::getInstance()->data());
    void refreshRoster(const ChessAction* accepted = nullptr);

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
        ChessCharacterInspector character;
        std::optional<float> scrollY;
        int equipmentId = -1;
        int equipmentType{};
        std::map<int, int> equipmentOrder;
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
        bool canEnlist{ };
        std::optional<UiRect> bonusSlot;
    };

    using AvatarDrop = ChessPreparationDrop;

    struct Control : ChessPanelControl
    {
        Control(ChessPreparationScreen& screen, std::string key) : ChessPanelControl(std::move(key)), screen(screen) {}

        ChessPreparationScreen& screen;
        ChessPreparationButtonOptions options;
        UiAction shortcut;
        int equipmentId = -1;
        bool tooltipBelow{ };
        bool previewsLevel{};
        std::vector<PanelTextSourceRow> tooltipRows;
        std::optional<std::string> label;
        std::optional<AvatarSource> avatarSource;
        std::optional<Color> attention;

        PointerResult onPointerEvent(const PointerEvent& event) override;
        ChessInfoCardContent touchContent() const override;
        void draw() override;
        // Other previews use the preparation screen's long-press and hover timers.
        bool drawPreview() const override { return ChessTermRegion::drawPreview(); }
        void bindPreview();
        bool hasPreview() const { return !tooltip.empty() || !tooltipRows.empty() || infoCard || equipmentId >= 0; }
    };

    Control* findControl(std::string_view key) const;
    std::unordered_map<std::string_view, Control*> controlsByKey_;
    UiFocusGroup* controls_{ };
    UiScrollArea* inspectorScroll_{};
    struct InspectorGrid;
    struct Cards;
    struct Guide;
    Guide* guide_{ };
    UIRenderer::Drawing content_;

    const ChessGameSession& session_;
    ChessGuiSessionAdapter &controller_;
    ChessGameplayObservation observation_;
    Page page_;
    std::vector<Page> history_;

    using PieceCard = ChessPreparationPieceCard;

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
    struct LevelCard;
    LevelCard* levelCard_{};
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
    Color noticeColor_ = ChessUiStyle::gold;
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
    int guideStep_{};
    std::size_t tipOffset_{ };
    bool benchNames_ = false;
    static constexpr int benchColumns = 10;
    UiPages benchPages_, shopPages_;
    int replacementIncomingId_ = -1;

    void rebuild(std::string focus = { });
    void rebuildAfterAction(std::string focus = {});
    void header();
    void stageSummary(UiRect frame);
    UiAction comboAction(int comboId = -1);
    struct DeploymentHelp
    {
        UiRect counter;
        ChessInfoCardContent card;
        std::string label;
        UiAction open;
        UiAction preview(UiRect source) const { return chessPreviewAction(source, card, label, open, counter); }
    };
    std::optional<DeploymentHelp> roster();
    void shop();
    void buyButton(UiRect frame, const ChessShopSlotAnalysis& offer, bool compact);
    void inspector();
    void pieceInspector();
    bool protagonistActions(UiRect frame);
    UiAction openLesson(int teacherId = -1);
    void equipmentInspector();
    void informationInspector();
    void neigongInspector();
    void footer(const std::optional<DeploymentHelp>& help);
    void guide();
    void finishGuide();
    bool guideAllows(const std::string& key) const;
    UiAction levelAction(UiRect anchor);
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
    void movePiece(UiFlow& ui, int id, int swapId = -1);
    UiAction equip(int equipmentId, int targetInstanceId);
    std::string focusKey();

    Control& button(std::string key, UiRect frame, std::optional<std::string> label, UiAction action,
        ChessPreparationButtonOptions options = {}, UiFocusGroup* parent = nullptr);
    void pieceCard(const ChessSessionPiece& piece, UiRect frame, bool compact);
    void drawPieceCard(const PieceCard& card, UiRect frame);
    std::vector<std::pair<int, UiRect>> pieceEquipmentFrames(const PieceCard& card, UiRect frame) const;
    std::map<int, UiRect> cardFrames() const;
    void animateCardsFrom(const std::map<int, UiRect>& previous);
    ChessPanelPlacement panelButtons(const ChessSessionPiece* piece = nullptr);
    void pager(UiRect frame, UiPages& pages, const std::string& key);
    bool turnPage(UiPoint at, int step);
    ChessInspectorBody& inspectorBody();
    void previewControl(const Control& control);
    void previewEquipment(int id, UiRect anchor);
    void clearPreview();
    void showTooltip(const Control& control);

    struct Tooltip
    {
        UiRect frame;
        PanelTextLayout layout;
        std::optional<ChessInfoCardContent> card;
    };

    std::optional<Tooltip> tooltip_;
    std::optional<UiRect> openedFrom_;
    ChessInfoCardContent equipmentInfo(int equipmentId) const;
    void showEquipmentDetails(int equipmentId, bool pin = true);
    void drawActionFeedback();
    enum class Notice { Success, Gain, Warning };
    void showNotice(UiRect anchor, std::string message, Notice kind);
    void dismissEquipmentPopover();
};
}    // namespace KysChess

#endif // KYS_SRC_CHESS_PREPARATION_SCREEN_H
