#ifndef KYS_SRC_TYPES_H
#define KYS_SRC_TYPES_H

#include "Point.h"
#include <cstdint>
#include <string>
#include <vector>

using MAP_INT = int16_t;

template <typename T>
struct MapSquare
{
    MapSquare() { }

    MapSquare(int size) :
        MapSquare() { resize(size); }

    ~MapSquare()
    {
        if (data_)
        {
            delete[] data_;
        }
    }

    // Does not preserve existing data.
    void resize(int x)
    {
        if (data_)
        {
            delete[] data_;
        }
        data_ = new T[x * x];
        line_ = x;
    }

    T& data(int x, int y) { return data_[x + line_ * y]; }

    T& data(int x) { return data_[x]; }

    int size() { return line_; }

    int squareSize() { return line_ * line_; }

    void setAll(T v)
    {
        for (int i = 0; i < squareSize(); i++)
        {
            data_[i] = v;
        }
    }

    void copyTo(MapSquare* ms)
    {
        for (int i = 0; i < squareSize(); i++)
        {
            ms->data_[i] = data_[i];
        }
    }

    void copyFrom(MapSquare* ms)
    {
        for (int i = 0; i < squareSize(); i++)
        {
            data_[i] = ms->data_[i];
        }
    }

private:
    T* data_ = nullptr;
    int line_ = 0;
};

using MapSquareInt = MapSquare<MAP_INT>;

enum
{
    ROLE_MAGIC_COUNT = 6,    // 2 per star tier (1★: 0-1, 2★: 2-3, 3★: 4-5)
    SLOTS_PER_STAR = 2,
};

// Capitalized member functions without underscores provide direct mutable access.

// Saved role data — Chess Mod: persisted base template (no leveling/equipment/inventory)
struct RoleSave
{
public:
    int ID = 0;
    int HeadID = 0;
    int FighterID{};
    int Cost = -1;
    int Sexual = 0;    // Gender: 0-Male, 1-Female, 2-Other
    int MaxHP = 0;
    int MPType = 0, MaxMP = 0;
    int Attack = 0, Speed = 0, Defence = 0;
    int Medicine = 0, UsePoison = 0, Detoxification = 0, AntiPoison = 0;
    int Fist = 0, Sword = 0, Knife = 0, Unusual = 0, HiddenWeapon = 0;
    int Knowledge = 0, Morality = 0;
    int AttackWithPoison = 0, AttackTwice = 0;
    int Fame = 0, IQ = 0;
    // 6 magic slots, 2 per star tier: [0-1]=1★, [2-3]=2★, [4-5]=3★
    int MagicID[ROLE_MAGIC_COUNT] = { };
    int MagicPower[ROLE_MAGIC_COUNT] = { };    // direct power value per slot
    std::string Name, Nick;

    static int normalizeMagicStar(int stars)
    {
        int maxStar = ROLE_MAGIC_COUNT / SLOTS_PER_STAR;
        if (stars < 1)
        {
            return 1;
        }
        if (stars > maxStar)
        {
            return maxStar;
        }
        return stars;
    }

    static int getMagicSlotStart(int stars)
    {
        return (normalizeMagicStar(stars) - 1) * SLOTS_PER_STAR;
    }

    static int getMagicSlotEnd(int stars)
    {
        int end = getMagicSlotStart(stars) + SLOTS_PER_STAR;
        return end > ROLE_MAGIC_COUNT ? ROLE_MAGIC_COUNT : end;
    }

    // Helper: how many magic slots available at a given star level
    static int getAvailableMagicSlots(int stars) { return (stars * 2 < ROLE_MAGIC_COUNT) ? stars * 2 : ROLE_MAGIC_COUNT; }
};

#endif // KYS_SRC_TYPES_H
