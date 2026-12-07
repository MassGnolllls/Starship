#include "SFModScript.h"

#include <map>
#include <string>
#include <cstring>
#include "libultraship/src/Context.h"
#include "resource/ResourceManager.h"
#include "resource/archive/ArchiveManager.h"
#include "port/resource/type/Script.h"

/*
 * Event scripts of the levels (ast_<level>/D_..._script tables): does a script ever tell its actor to fire?
 *
 * A script table resource lists its scripts as CRCs of ScriptCMDs resources. The game only keeps the pointers
 * to the commands, so the table file is read again here to find the script and its length. Every command is
 * two u16 words; EVOP_SET_ACTION carries the action in the second word.
 */

namespace {

struct Key {
    std::string table;
    int32_t index;
    bool operator<(const Key& o) const {
        return (table < o.table) || ((table == o.table) && (index < o.index));
    }
};

std::map<Key, uint32_t> sCache; // bit n: action n appears in the script (bit 31: script not found)

uint64_t ReadU64(const char* p, bool big) {
    uint64_t v = 0;

    for (int i = 0; i < 8; i++) {
        uint8_t b = (uint8_t) p[big ? i : (7 - i)];
        v = (v << 8) | b;
    }
    return v;
}

uint32_t ReadU32(const char* p, bool big) {
    uint32_t v = 0;

    for (int i = 0; i < 4; i++) {
        uint8_t b = (uint8_t) p[big ? i : (3 - i)];
        v = (v << 8) | b;
    }
    return v;
}

uint32_t ScanScript(const char* tablePath, int32_t index) {
    std::string path = tablePath;

    if (path.rfind("__OTR__", 0) == 0) {
        path = path.substr(7);
    }
    auto resourceManager = Ship::Context::GetInstance()->GetResourceManager();
    auto file = resourceManager->GetArchiveManager()->LoadFile(path);

    if ((file == nullptr) || (file->Buffer == nullptr) || (file->Buffer->size() < 0x44)) {
        return 1u << 31;
    }
    const char* data = file->Buffer->data();
    size_t size = file->Buffer->size();
    bool big = data[0] == 1;
    uint32_t count = ReadU32(data + 0x40, big);

    if ((index < 0) || ((uint32_t) index >= count) || (0x44 + 8 * (size_t) (index + 1) > size)) {
        return 1u << 31;
    }
    uint64_t crc = ReadU64(data + 0x44 + 8 * index, big);
    const std::string* name = resourceManager->GetArchiveManager()->HashToString(crc);

    if (name == nullptr) {
        return 1u << 31;
    }
    auto res = std::dynamic_pointer_cast<SF64::ScriptCMDs>(resourceManager->LoadResource(*name));

    if (res == nullptr) {
        return 1u << 31;
    }
    uint32_t actions = 0;
    const std::vector<uint16_t>& cmds = res->mCommands;

    for (size_t k = 0; k + 1 < cmds.size(); k += 2) {
        // EV_OPC(EVOP_SET_ACTION): opcode 112 in bits 9-15
        if (((cmds[k] >> 9) & 0x7F) == 112) {
            uint16_t action = cmds[k + 1];

            if (action < 31) {
                actions |= 1u << action;
            }
        }
    }
    return actions;
}

} // namespace

extern "C" uint32_t SFModScript_Actions(const char* tablePath, int32_t index) {
    if (tablePath == nullptr) {
        return 1u << 31;
    }
    Key key = { tablePath, index };
    auto it = sCache.find(key);

    if (it != sCache.end()) {
        return it->second;
    }
    uint32_t actions = ScanScript(tablePath, index);

    sCache[key] = actions;
    return actions;
}
