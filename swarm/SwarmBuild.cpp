#include "SwarmBuild.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <vector>

namespace KysChess::Swarm
{
namespace
{
int learned(const auto& levels)
{
    return static_cast<int>(std::ranges::count_if(levels, [](auto level) { return bool(level); }));
}
}

Build::Build(Hero hero, const Table<Perk, int>& perks, Stage page, const Legacy& legacy, Studies studies, int masteryCount) :
    hero_(hero), page_(page), studies_(studies), perks_(perks), masteryCount_(masteryCount)
{
    for (int i = 0; i < id(Slot::Count); ++i) outfit_[i] = legacy.equipped(Slot(i));
    collected_ = legacy.collected();
    traits_.fill(Trait::Count);
    for (int i = 0; i < id(Trait::Count); ++i) available_[i] = legacy.knows(Trait(i));
    for (int i = 0; i < id(Relic::Count); ++i) unlocked_[i] = legacy.unlocked(Relic(i));
    arts_[id(Heroes[id(hero)].start)] = 1;
    rerolls_ = 4 + (hero == Hero::Wanderer) + 2 * (hero == Hero::Trickster) + perks[id(Perk::Destiny)];
    banishes_ = 3 + (hero == Hero::Scholar || hero == Hero::Trickster) + perks[id(Perk::Destiny)];
    skips_ = 3 + perks[id(Perk::Destiny)] / 2;
    recalculate();
}

void Build::setActiveLinks(int count)
{
    if (activeLinks_ == count) return;
    activeLinks_ = count;
    if (hero_ == Hero::Scholar) recalculate();
}

bool Build::matches(Art art, InnerSkill inner) const
{
    const auto& harmony = Harmonies[id(art)];
    return (rank(art) || studies_.allows(taughtBy(art))) &&
        (Arts[id(art)].pair == inner || (harmony.inner == inner && studies_.allows(harmony.need)));
}

Art Build::partner(InnerSkill inner) const
{
    Art best = Art::Count;
    for (int i = 0; i < id(Art::Count); ++i)
        if (matches(Art(i), inner) && (best == Art::Count || arts_[i] > rank(best))) best = Art(i);
    return best;
}

InnerSkill Build::partner(Art art) const
{
    const auto primary = Arts[id(art)].pair;
    const auto other = Harmonies[id(art)].inner;
    return matches(art, other) && rank(other) && !rank(primary) ? other : primary;
}

bool Build::harmonious(Art art) const
{
    const auto& harmony = Harmonies[id(art)];
    const int needed = hero_ == Hero::Scholar ? FormRank - 1 : FormRank;
    return rank(art) >= needed && rank(harmony.inner) && studies_.allows(harmony.need);
}

bool Build::evolved(Art art) const
{
    return rank(art) >= masteryRank() && (rank(Arts[id(art)].pair) || harmonious(art));
}

bool Build::comboActive(Combo combo) const
{
    const auto& spec = Combos[id(combo)];
    return rank(spec.primary) >= comboRank(combo) && rank(spec.partner) > 0;
}

Combo Build::activeComboFor(Art primary, Art partner) const
{
    for (int i = 0; i < id(Combo::Count); ++i)
        if (Combos[i].primary == primary && Combos[i].partner == partner && comboActive(Combo(i))) return Combo(i);
    return Combo::Count;
}

bool Build::hasComboPartner(Art art) const
{
    for (const auto& combo : Combos)
    {
        if (combo.primary == art && rank(combo.partner)) return true;
        if (combo.partner == art && rank(combo.primary)) return true;
    }
    return false;
}

int Build::artCount() const { return learned(arts_); }
bool Build::opening() const
{
    const int start = id(Heroes[id(hero_)].start);
    if (artCount() != 1 || innerCount() || arts_[start] >= FormRank) return false;
    if (!bannedArts_[start] && arts_[start] < ArtMax) return true;
    for (int i = 0; i <= id(Art::Frost); ++i)
        if (!bannedArts_[i] && arts_[i] < ArtMax) return true;
    return false;
}
int Build::innerCount() const { return learned(innerSkills_); }
int Build::relicCount() const { return learned(relics_); }

int Build::value(Gear gear) const
{
    const auto piece = worn(slotOf(gear));
    return piece.gear == gear ? Equipment[id(gear)].value(piece.rank) : 0;
}

int Build::pieces(Suit suit) const
{
    return int(std::ranges::count_if(outfit_, [suit](Piece p) { return p && suitOf(p.gear) == suit; }));
}

int Build::largestSet() const
{
    int best{};
    for (int i = 0; i < id(Suit::Count); ++i) best = std::max(best, pieces(Suit(i)));
    return best;
}

void Build::remove(Slot slot)
{
    outfit_[id(slot)] = {};
    recalculate();
}

int Build::damage(Art art, int rank) const
{
    const auto path = form(art);
    const int base = Arts[id(art)].damageAt(rank);
    if (art == Art::Fist && path == Form::Second) return percentOf(base, 100 + Balance::FistDamage);
    if (art == Art::Swords && path == Form::First) return percentOf(base, 100 - Balance::SwordPenalty);
    if (art == Art::Flames && path == Form::Second) return percentOf(base, 100 - Balance::FlamePenalty);
    if (art == Art::Venom && path == Form::Second) return percentOf(base, 100 + Balance::VenomDamage);
    if (art == Art::Bell && path == Form::First) return percentOf(base, 100 + Balance::BellDamage);
    if (art == Art::Stars && path == Form::Second) return percentOf(base, 100 + Balance::StarsDamage);
    return base;
}

int Build::cooldown(Art art, int rank) const
{
    const float rate = stats_.rate * (art == Art::Frost && form(art) == Form::First ? multiplier(Balance::FrostRate) : 1.f);
    return Arts[id(art)].cooldownAt(rank, rate);
}

int Build::evolvedCount() const
{
    int count{};
    for (int i = 0; i < id(Art::Count); ++i) count += evolved(Art(i));
    return count;
}

void Build::recalculate()
{
    constexpr float BaseSpeed = 152.f;
    const auto hero = [this](Hero h) { return int(h == hero_); };
    stats_ = {
        .life = 110 + perks_[id(Perk::Vigor)] * 8 + 28 * rank(InnerSkill::Vitality)
            + 45 * has(Relic::Jade) + 40 * hero(Hero::Beggar)
            + 35 * hero(Hero::Simpleton) + 25 * hero(Hero::Outcast),
        .speed = BaseSpeed * (1.f + .09f * rank(InnerSkill::Step) + .03f * perks_[id(Perk::Footwork)]
            + .08f * hero(Hero::Swordsman) + .10f * hero(Hero::Maiden)
            + .09f * hero(Hero::Imp) + .14f * hero(Hero::Invincible)),
        .power = 1.f + growth_ * .05f + .18f * rank(InnerSkill::Force)
            + .04f * perks_[id(Perk::Might)] + .18f * hero(Hero::Beggar)
            + .08f * (evolvedCount() + activeLinks_) * hero(Hero::Scholar),
        .rate = 1.f + .16f * rank(InnerSkill::Haste) + .18f * hero(Hero::Swordsman)
            + .22f * hero(Hero::Invincible),
        .size = 1.f + .15f * rank(InnerSkill::Reach) + .25f * hero(Hero::Fox) + .2f * hero(Hero::Master)
            + .15f * hero(Hero::Scholar),
        .experience = 1.f + .18f * rank(InnerSkill::Insight) + .04f * perks_[id(Perk::Learning)]
            + .2f * hero(Hero::Wanderer) + .15f * hero(Hero::Scholar) + masteryCount_ * FeatXpBonusStep,
        .protection = .12f * rank(InnerSkill::Tenacity) + .2f * has(Relic::Robe) + .25f * hero(Hero::Master)
            + .20f * hero(Hero::Monk) + .10f * hero(Hero::Simpleton),
        .armor = 3 * rank(InnerSkill::Tenacity) + 2 * rank(InnerSkill::Vitality) + 3 * has(Relic::Robe)
            + 3 * hero(Hero::Master) + 4 * hero(Hero::Monk) + 2 * hero(Hero::Simpleton),
        .magnet = 98.f + 56.f * rank(InnerSkill::Magnet) + 80.f * has(Relic::Pearl) + 45.f * hero(Hero::Prince),
        .fortune = 1.f + .4f * rank(InnerSkill::Fortune) + .45f * hero(Hero::Trickster),
        .critical = 5 + 12 * rank(InnerSkill::Precision) + 10 * has(Relic::Needle) + 22 * hero(Hero::Maiden)
            + 10 * hero(Hero::Outcast) + 30 * hero(Hero::Swordmaiden),
        .regeneration = 4 * rank(InnerSkill::Breath) + perks_[id(Perk::Renewal)] + 5 * hero(Hero::Healer)
            + 4 * hero(Hero::Monk),
        .bonus = rank(InnerSkill::Volley) + 2 * has(Relic::Bow) + hero(Hero::Prince),
        .dashDelay = ticks(3.2f - .32f * rank(InnerSkill::Step) - .65f * hero(Hero::Fox)
            - .5f * hero(Hero::Imp) - .6f * has(Relic::Gourd)),
        .guardDelay = ticks(std::max(3.0f, 6.5f - .45f * rank(InnerSkill::Tenacity)
            - .6f * (pieces(Suit::Iron) >= 2) - 1.0f * has(Trait::Guard))),
    };
    stats_.life += value(Gear::Crocodile) - 12*has(Trait::Swift);
    if (has(Trait::Smith))
    {
        stats_.life += 16*int(std::ranges::count_if(outfit_, [](Piece p) { return bool(p); }));
        if (largestSet() >= 2) stats_.size += .2f;
    }
    stats_.speed += BaseSpeed*(value(Gear::Silk)*.01f + .14f*has(Trait::Swift) - .06f*has(Trait::Guard));
    stats_.critical = std::min(100, stats_.critical + value(Gear::Needles)
        + 8*(pieces(Suit::Venom) >= 2) + 16*has(Trait::Hawk));
    pairing_ = activePairing(collected_, [this](Slot slot) { return worn(slot); });
    if (pairing_ == Pairing::Focus) stats_.rate += value(Gear::Mercy)*.05f;
    else stats_.regeneration += value(Gear::Mercy);
    if (pairing_ == Pairing::Rain)
    {
        stats_.bonus += 2;
        stats_.power -= .18f;
    }
    if (pairing_ == Pairing::Rime) stats_.dashDelay += ticks(.5f);
    if (pairing_ == Pairing::Venom) stats_.power -= .1f;
    if (pairing_ == Pairing::Brawl) stats_.size -= .15f;
    if (pairing_ == Pairing::Blaze) stats_.speed -= BaseSpeed*.1f;
    stats_.size += value(Gear::Ring)*.01f;
    stats_.protection = std::min(.9f, stats_.protection + .10f*(pieces(Suit::Iron) >= 2) + .14f*has(Trait::Guard));
    stats_.armor += 3*(pieces(Suit::Iron) >= 2) + 4*has(Trait::Guard);
    if (pieces(Suit::Wind) >= 2) stats_.dashDelay -= ticks(.5f);
    stats_.magnet += 75*has(Trait::Pilgrim);
    stats_.experience += .28f*has(Trait::Student);
    stats_.power += .12f*evolvedCount()*has(Trait::Scholar) - .1f*has(Trait::Student) - .12f*has(Trait::Volley);
    stats_.bonus += has(Trait::Volley);
    if (hero_ == Hero::Swordmaiden) stats_.life = std::max(45, percentOf(stats_.life, Balance::SwordmaidenLife));
}

void Build::take(Choice choice)
{
    switch (choice.gift)
    {
    case Gift::Technique:
        assert((arts_[choice.key] || artCount() < ArtLimit) && arts_[choice.key] + choice.ranks <= ArtMax);
        arts_[choice.key] += choice.ranks;
        break;
    case Gift::Inner:
        assert((innerSkills_[choice.key] || innerCount() < InnerLimit) && innerSkills_[choice.key] + choice.ranks <= InnerMax);
        innerSkills_[choice.key] += choice.ranks;
        break;
    case Gift::Treasure:
        assert(unlocked_[choice.key] && !relics_[choice.key] && relicCount() < RelicLimit);
        relics_[choice.key] = true;
        break;
    case Gift::Gear:
    case Gift::Temper:
        assert(choice.ranks >= 1 && choice.ranks <= GearMax);
        outfit_[id(slotOf(Gear(choice.key)))] = {Gear(choice.key), choice.ranks};
        break;
    case Gift::Form:
        assert(arts_[choice.key] >= FormRank && forms_[choice.key] == Form::None);
        forms_[choice.key] = Form(choice.ranks);
        break;
    case Gift::Trait:
        assert(available_[choice.key] && traits_[choice.key/TraitPool] == Trait::Count);
        traits_[choice.key/TraitPool] = Trait(choice.key);
        break;
    case Gift::Power: ++growth_; break;
    case Gift::Refresh: rerolls_ += 3; banishes_ += 2; break;
    default: return;
    }
    recalculate();
}

Offer Build::draw(ChessRunRandom& rng, Source source, Relic treasure) const
{
    return generate(rng, source, nullptr, treasure);
}

Offer Build::formChoice(Art art, bool hidden) const
{
    assert(rank(art) >= FormRank && form(art) == Form::None);
    Offer offer;
    offer.count = hidden ? 3 : 2;
    for (int i = 0; i < offer.count; ++i) offer.cards[i] = {Gift::Form, id(art), i+1};
    return offer;
}

Offer Build::traitChoice(ChessRunRandom& rng, int row, const Offer* previous) const
{
    std::vector<Choice> pool;
    for (int i = row*TraitPool; i < (row+1)*TraitPool; ++i)
        if (available_[i]) pool.push_back({Gift::Trait, i});
    Offer offer;
    offer.alternatives = pool.size() > offer.cards.size();
    for (auto& card : offer.cards)
    {
        const auto unseen = [&](Choice c) { return !previous || !std::ranges::contains(previous->cards, c); };
        const auto fresh = std::ranges::partition(pool, unseen).begin() - pool.begin();
        const int count = fresh ? int(fresh) : int(pool.size());
        const auto i = rng.nextInt(ChessRngStream::Reward, count);
        card = pool[i];
        pool.erase(pool.begin() + i);
    }
    return offer;
}

Offer Build::equipment(ChessRunRandom& rng, Source source, int grade, Suit specialty, const Offer* previous) const
{
    assert(source == Source::Arsenal || source == Source::Shrine);
    Offer offer{source};
    offer.alternatives = true;
    for (int i = 0; i < id(Slot::Count); ++i)
    {
        const auto slot = Slot(i);
        const auto current = worn(slot);
        std::array<Gear, id(Suit::Count)> pool{};
        int n{};
        auto featured = Gear::Count;
        for (int j = 0; j < id(Suit::Count); ++j)
        {
            const auto piece = pieceOf(Suit(j), slot);
            if (piece == current.gear && grade <= current.rank) continue;
            if (previous && previous->cards[i].key == id(piece)) continue;
            if (Suit(j) == specialty) featured = piece;
            pool[n++] = piece;
        }
        // An arsenal displays its own set on the first visit. Already worn
        // pieces that would not improve, rerolls and officer drops use the pool.
        const auto gear = featured != Gear::Count ? featured : pool[rng.nextInt(ChessRngStream::Reward, n)];
        offer.cards[i] = {Gift::Gear, id(gear), grade};
    }
    return offer;
}

bool Build::canReroll(const Offer& offer) const
{
    return rerolls_ > 0 && offer.alternatives;
}

bool Build::canBanish(const Offer& offer, int index) const
{
    if (banishes_ <= 0 || index < 0 || index >= offer.count) return false;
    if (offer.source != Source::Level && offer.source != Source::Stele && offer.source != Source::Chest) return false;
    const auto gift = offer.cards[index].gift;
    return gift == Gift::Technique || gift == Gift::Inner || gift == Gift::Treasure;
}

bool Build::canSkip(const Offer& offer) const
{
    if (skips_ <= 0) return false;
    const auto first = offer.cards[0].gift;
    if (first == Gift::Form || first == Gift::Trait || first == Gift::Gear || first == Gift::Challenge) return false;
    return offer.source == Source::Level || offer.source == Source::Stele || offer.source == Source::Chest;
}

void Build::reroll(ChessRunRandom& rng, Offer& offer)
{
    assert(canReroll(offer));
    --rerolls_;
    const auto first = offer.cards.front();
    if (first.gift == Gift::Gear) offer = equipment(rng, offer.source, first.ranks, Suit::Count, &offer);
    else if (first.gift == Gift::Trait) offer = traitChoice(rng, first.key/TraitPool, &offer);
    else offer = generate(rng, offer.source, &offer);
}

bool Build::banish(ChessRunRandom& rng, Offer& offer, int index)
{
    if (!canBanish(offer, index)) return false;
    const auto card = offer.cards[index];
    if (card.gift == Gift::Technique) bannedArts_[card.key] = true;
    else if (card.gift == Gift::Inner) bannedInners_[card.key] = true;
    else if (card.gift == Gift::Treasure) bannedRelics_[card.key] = true;
    --banishes_;
    // Replace only the banished slot with an unseen candidate from the reduced pool.
    const auto replacement = generate(rng, offer.source, &offer);
    Choice fresh = replacement.cards[0];
    for (int i = 0; i < replacement.count; ++i)
    {
        const auto candidate = replacement.cards[i];
        bool duplicate{};
        for (int j = 0; j < offer.count; ++j)
            if (j != index && offer.cards[j] == candidate) duplicate = true;
        if (!duplicate)
        {
            fresh = candidate;
            break;
        }
    }
    offer.cards[index] = fresh;
    offer.alternatives = replacement.alternatives;
    return true;
}

void Build::spendSkip()
{
    assert(skips_ > 0);
    --skips_;
}

Offer Build::generate(ChessRunRandom& rng, Source source, const Offer* previous, Relic treasure) const
{
    assert(source != Source::Scroll && source < Source::Map);
    if (source == Source::Spring)
        return {source, {Choice{Gift::Heal}, Choice{Gift::Magnet}, Choice{Gift::Refresh}}};
    if (isChallenge(source))
        return {source, {Choice{Gift::Challenge}, Choice{Gift::Power}, Choice{Gift::Insight}}};

    // Draw without replacement. A reroll uses unseen options first, even when a category is nearly exhausted.
    struct Candidate { Choice card; int weight; };
    std::vector<Candidate> pool;
    const auto add = [&](Choice card, int weight) {
        pool.push_back({card, previous && std::ranges::contains(previous->cards, card) ? 0 : weight});
    };
    if (source == Source::Chest)
    {
        if (relicCount() < RelicLimit)
            for (int i = 0; i < id(Relic::Count); ++i)
                if (unlocked_[i] && !relics_[i] && !bannedRelics_[i]) add({Gift::Treasure, i}, 1);
    }
    else
    {
        if (source == Source::Forge)
            for (auto piece : outfit_)
                if (piece && piece.rank < GearMax) add({Gift::Temper, id(piece.gear), piece.rank+1}, 12);
        const bool full = artCount() == ArtLimit;
        const bool introductory = source == Source::Level && opening();
        for (int i = 0; i < id(Art::Count); ++i)
        {
            const int level = arts_[i];
            if (level == ArtMax || bannedArts_[i] || (!level && (full || !studies_.allows(taughtBy(Art(i)))))) continue;
            if (introductory && !level && Art(i) > Art::Frost) continue;
            const bool forge = source == Source::Forge;
            if (forge && !level) continue;
            const int weight = level ? 10 : hasComboPartner(Art(i)) ? 7 : rank(partner(Art(i))) ? 6 : 2;
            add({Gift::Technique, i, std::min(ArtMax - level, forge ? 2 : 1)}, weight);
        }
        if (source != Source::Forge && !introductory)
        {
            const bool filled = innerCount() == InnerLimit;
            for (int i = 0; i < id(InnerSkill::Count); ++i)
            {
                const int level = innerSkills_[i];
                if (level == InnerMax || bannedInners_[i] || (!level && filled)) continue;
                const auto art = partner(InnerSkill(i));
                const bool paired = art != Art::Count && rank(art);
                if (!level && InnerSkill(i) == InnerSkill::Reversal && art == Art::Count) continue;
                if (!level && InnerSkill(i) == InnerSkill::Toad && !paired && !value(Gear::Snake)) continue;
                const bool stele = source == Source::Stele;
                add({Gift::Inner, i, std::min(InnerMax - level, stele ? 2 : 1)},
                    (paired && !level ? 8 : level ? 3 : 1) * (stele ? 6 : 1));
            }
        }
    }
    Offer result{source};
    result.alternatives = pool.size() > result.cards.size();
    // A signature chest reserves one eligible choice. Rerolls, banishment
    // replacements and drops still draw from the ordinary pool.
    int first{};
    if (treasure != Relic::Count)
    {
        const auto featured = std::ranges::find(pool, Choice{Gift::Treasure, id(treasure)}, &Candidate::card);
        if (featured != pool.end())
        {
            result.cards[first++] = featured->card;
            pool.erase(featured);
        }
    }
    constexpr Gift fallback[]{Gift::Power, Gift::Heal, Gift::Insight};
    int extra{};
    for (int i = first; i < result.count; ++i)
    {
        auto& card = result.cards[i];
        if (pool.empty())
        {
            card = {fallback[extra++]};
            continue;
        }
        // At least one tempering option appears when there is room to improve
        // worn equipment. A reroll still prioritizes unseen choices.
        const bool temper = &card == result.cards.data() && std::ranges::any_of(pool, [](const Candidate& entry) {
            return entry.weight && entry.card.gift == Gift::Temper;
        });
        const auto weight = [temper](const Candidate& entry) {
            return temper && entry.card.gift != Gift::Temper ? 0 : entry.weight;
        };
        int total{};
        for (const auto& entry : pool) total += weight(entry);
        const auto pick = [&](int limit) { return rng.nextInt(ChessRngStream::Reward, limit); };
        int roll = pick(total ? total : static_cast<int>(pool.size()));
        const auto selected = std::ranges::find_if(pool, [&](const auto& entry) {
            roll -= total ? weight(entry) : 1;
            return roll < 0;
        });
        card = selected->card;
        pool.erase(selected);
    }
    return result;
}
} // namespace KysChess::Swarm
