// Generated from game.win (Switch build 4FCC0B0A5B4C63F5): room asset index -> the game's own save-point name.
// Only text, no art. Indexes are positions in the ROOM chunk.
#pragma once
namespace ut {
struct RoomName { int index; const char* text; };
inline constexpr RoomName kRoomNames[] = {
    {6, "Ruins - Entrance"},
    {12, "Ruins - Leaf Pile"},
    {18, "Ruins - Mouse Hole"},
    {31, "Ruins - Home"},
    {44, "Snowdin - Ruins Exit"},
    {46, "Snowdin - Box Road"},
    {56, "Snowdin - Spaghetti"},
    {61, "Snowdin - Dog House"},
    {68, "Snowdin - Town"},
    {83, "Waterfall - Checkpoint"},
    {86, "Waterfall - Hallway"},
    {94, "Waterfall - Crystal"},
    {110, "Waterfall - Bridge"},
    {114, "Waterfall - Trash Zone"},
    {116, "Waterfall - Quiet Area"},
    {128, "Waterfall - Temmie Village"},
    {134, "Waterfall - Undyne Arena"},
    {139, "Hotland - Laboratory Entrance"},
    {145, "Hotland - Magma Chamber"},
    {155, "Hotland - Core View"},
    {164, "Hotland - Bad Opinion Zone"},
    {176, "Hotland - Spider Entrance"},
    {183, "Hotland - Hotel Lobby"},
    {196, "Hotland - Core Branch"},
    {210, "Hotland - Core End"},
    {216, "Castle Elevator"},
    {219, "New Home"},
    {231, "Last Corridor"},
    {232, "Throne Entrance"},
    {235, "Throne Room"},
    {236, "The End"},
    {246, "True Laboratory"},
    {251, "True Lab - Bedroom"},
};
inline const char* RoomText(int index) {
    for (const auto& r : kRoomNames)
        if (r.index == index) return r.text;
    return "";
}
} // namespace ut
