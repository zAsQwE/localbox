// Local-only patch builder for an extracted game or mod RomFS. No keys or NSP packing.
#include "game_patch.hpp"
#include <iostream>
int main(int argc, char **argv) {
    if (argc != 4) {
        std::cerr << "Usage: localbox-patch-romfs INPUT_ROMFS OUTPUT_ROMFS SERVER_IPV4\n";
        return 2;
    }
    std::vector<app::PatchFile> plan;
    std::string error;
    if (!app::planGamePatch({argv[1]}, argv[3], plan, error) ||
        !app::applyGamePatch(argv[2], std::string(argv[2]) + ".localbox-backup", plan, error)) {
        std::cerr << error << '\n';
        return 1;
    }
    std::cout << "Patched " << plan.size() << " files. Game must use HTTP/WS port 80.\n";
}
