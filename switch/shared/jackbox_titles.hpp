// LocalBox for Switch — Jackbox games released on the Switch: the launcher shows them (with the
// name and icon the console has), the trust module adds the LocalBox CA for them only.
// Ids and server hosts come from the games' own jbg.config.jet (romfs).
#pragma once

namespace app {

enum class Protocol {
    Ecast,     // packs 7+, Party Starter, Naughty Pack, Survey Scramble: LocalBox works
    Blobcast,  // packs 3–6 (blobcast-test.jackboxgames.com): LocalBox does not serve these yet
    Unknown,   // older games rebuilt later; config says ecast, not tried yet
};

struct JackboxTitle {
    unsigned long long id;
    const char* name;   // used only when the console has no name for it
    Protocol protocol;
};

inline constexpr JackboxTitle kJackboxTitles[] = {
    {0x0100AE5003EE6000ULL, "The Jackbox Party Pack", Protocol::Blobcast},
    {0x010015D003EE4000ULL, "The Jackbox Party Pack 2", Protocol::Unknown},
    {0x0100CC80013D6000ULL, "The Jackbox Party Pack 3", Protocol::Blobcast},
    {0x0100E1F003EE8000ULL, "The Jackbox Party Pack 4", Protocol::Blobcast},
    {0x01006FE0096AC000ULL, "The Jackbox Party Pack 5", Protocol::Blobcast},
    {0x01005A400DB52000ULL, "The Jackbox Party Pack 6", Protocol::Blobcast},
    {0x01007F30113A6000ULL, "The Jackbox Party Pack 7", Protocol::Ecast},
    {0x010050F015280000ULL, "The Jackbox Party Pack 8", Protocol::Ecast},
    {0x0100BFB018134000ULL, "The Jackbox Party Pack 9", Protocol::Ecast},
    {0x0100C9F01B526000ULL, "The Jackbox Party Pack 10", Protocol::Ecast},
    {0x0100E5B022310000ULL, "The Jackbox Party Pack 11", Protocol::Ecast},
    {0x0100814017CB6000ULL, "The Jackbox Party Starter", Protocol::Ecast},
    {0x010051001E4D6000ULL, "The Jackbox Naughty Pack", Protocol::Ecast},
    {0x010008C01FB12000ULL, "Jackbox Survey Scramble", Protocol::Ecast},
    {0x0100AF100EE76000ULL, "Quiplash 2 InterLASHional", Protocol::Unknown},
    {0x010015A0113E0000ULL, "Quiplash", Protocol::Unknown},
    {0x0100F7800A434000ULL, "Drawful 2", Protocol::Unknown},
    {0x01002AC0113DE000ULL, "Fibbage XL", Protocol::Blobcast},
};

inline const JackboxTitle* findJackboxTitle(unsigned long long id) {
    for (auto& title : kJackboxTitles) if (title.id == id) return &title;
    return nullptr;
}

}  // namespace app
