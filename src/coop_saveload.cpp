#include "coop_config.h"
#include "coop_log.h"
#include "offsets_generals_108.h"
#include <windows.h>
#include <shlobj.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

bool CoopSideband_SendToAll(const void* data, int len);
int CoopCore_GetLocalSlot();
bool IsCoopMatchActive();
void CoopAi_ResetForNewGame();

namespace {

constexpr uint32_t kCoopSidebandMagic = 0x434F4F50u; // "COOP"
constexpr uint8_t kPktType_SaveHdr   = 2;
constexpr uint8_t kPktType_SaveChunk = 3;
constexpr uint8_t kPktType_SaveAck   = 4;
constexpr uint8_t kPktType_ExecLoad  = 5;
constexpr uint32_t kChunkPayloadMax  = 1024;
constexpr const char* kSyncSaveFile  = "coop_sync.sav";

#pragma pack(push, 1)
struct SaveHdrPacket {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint16_t reserved;
    uint32_t transferId;
    uint32_t totalBytes;
    uint32_t totalChunks;
    uint32_t fileCrc32;
    uint32_t saveFrame;
};

struct SaveChunkPacket {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint16_t chunkLen;
    uint32_t transferId;
    uint32_t chunkIdx;
    uint8_t data[kChunkPayloadMax];
};

struct SaveAckPacket {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint16_t status; // 1 = READY
    uint32_t transferId;
    uint32_t fileCrc32;
    int32_t guestSlot;
};

struct ExecLoadPacket {
    uint32_t magic;
    uint8_t version;
    uint8_t type;
    uint16_t reserved;
    uint32_t transferId;
    uint32_t targetFrame;
    uint32_t fileCrc32;
    uint32_t saveFrame;
};
#pragma pack(pop)

struct AvailableGameInfoArg {
    void* filenameAscii;   // +0x00
    void* saveGameMap;     // +0x04
    void* primalMap;       // +0x08
    void* mapLabel;        // +0x0C
    uint32_t date[4];      // +0x10
    void* campaignSide;    // +0x20
    int32_t missionNumber; // +0x24
    void* descUnicode;     // +0x28
    int32_t saveFileType;  // +0x2C
    void* missionMapName;  // +0x30
    uint32_t pad1;         // +0x34
    uint32_t pad2;         // +0x38
};
static_assert(sizeof(AvailableGameInfoArg) == 0x3C, "AvailableGameInfoArg size mismatch");

// Host transfer state
bool g_pendingSaveRequest = false;
bool g_pendingLoadRequest = false;
bool g_inCoopLoadGame = false;

uint32_t g_txTransferId = 0;
std::vector<uint8_t> g_txBytes;
uint32_t g_txCrc32 = 0;
uint32_t g_txSaveFrame = 0;
uint32_t g_txTotalChunks = 0;
uint32_t g_txNextChunk = 0;
bool g_txActive = false;
bool g_txReadySlots[8] = {};
DWORD g_txLastBurstTick = 0;
DWORD g_txStartTick = 0;

// Guest receive state
uint32_t g_rxTransferId = 0;
uint32_t g_rxTotalBytes = 0;
uint32_t g_rxTotalChunks = 0;
uint32_t g_rxExpectedCrc = 0;
uint32_t g_rxSaveFrame = 0;
std::vector<uint8_t> g_rxBuf;
std::vector<uint8_t> g_rxChunkMask;
uint32_t g_rxChunksGot = 0;
bool g_rxReady = false;
DWORD g_rxLastAckTick = 0;

// Scheduled synchronized execution frame (both Host & Guests)
bool g_execLoadScheduled = false;
uint32_t g_execLoadTransferId = 0;
uint32_t g_execLoadTargetFrame = 0;
uint32_t g_execLoadCrc32 = 0;
int g_completedLoads = 0;
int g_completedSaves = 0;

// Test harness / Auto-continue state
bool g_testSaveSent = false;
bool g_testLoadSent = false;
bool g_autoContinueScheduled = false;

std::string g_statusText = "Idle";

uint32_t ComputeCrc32(const uint8_t* data, size_t len) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < len; ++i) {
        crc ^= data[i];
        for (int b = 0; b < 8; ++b) {
            crc = (crc & 1) ? ((crc >> 1) ^ 0xEDB88320u) : (crc >> 1);
        }
    }
    return ~crc;
}

std::string GetSyncSaveFullPath() {
    char docs[MAX_PATH] = {};
    if (!SHGetSpecialFolderPathA(nullptr, docs, CSIDL_PERSONAL, TRUE)) {
        return "";
    }
    std::string dir = std::string(docs) + "\\Command and Conquer Generals Data\\Save";
    CreateDirectoryA((std::string(docs) + "\\Command and Conquer Generals Data").c_str(), nullptr);
    CreateDirectoryA(dir.c_str(), nullptr);
    return dir + "\\" + kSyncSaveFile;
}

int GetConnectedPeerCount() {
    void* net = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);
    if (!net) return 1;
    void** vtbl = *reinterpret_cast<void***>(net);
    using FnIsConn = uint8_t(__thiscall*)(void*, int);
    auto fnIsConn = reinterpret_cast<FnIsConn>(vtbl[0xA8 / 4]);
    int n = 0;
    for (int i = 0; i < 8; ++i) {
        if (fnIsConn(net, i)) n++;
    }
    return n > 0 ? n : 1;
}

bool AreAllGuestsReady() {
    void* net = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);
    if (!net) return true;
    void** vtbl = *reinterpret_cast<void***>(net);
    using FnIsConn = uint8_t(__thiscall*)(void*, int);
    auto fnIsConn = reinterpret_cast<FnIsConn>(vtbl[0xA8 / 4]);
    for (int i = 1; i < 8; ++i) {
        if (fnIsConn(net, i) && !g_txReadySlots[i]) {
            return false;
        }
    }
    return true;
}

bool PerformLocalSave(void* gameLogic, uint32_t curFrame) {
    void* gameState = *reinterpret_cast<void**>(gen108::kPtr_TheGameState);
    if (!gameState || !gameLogic) return false;

    using FnAsciiAssign = void(__thiscall*)(void*, const char*);
    using FnSaveGame = int(__thiscall*)(void* gs, void* filenameAscii, void* descUnicode, int saveType, uint8_t keepInfo);

    // Temporarily set m_gameMode = 0 (GAME_SINGLE_PLAYER) so the .sav file records SP load screen
    // and can be cleanly loaded both in co-op and singleplayer without MultiplayerLoadScreen!
    int* modePtr = reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(gameLogic) + gen108::kOff_GameLogic_GameMode);
    int savedMode = *modePtr;
    *modePtr = 0;

    void* fnAscii = nullptr;
    reinterpret_cast<FnAsciiAssign>(gen108::kFn_AsciiString_Assign)(&fnAscii, kSyncSaveFile);

    int rc = reinterpret_cast<FnSaveGame>(gen108::kFn_GameState_SaveGame)(gameState, fnAscii, nullptr, 0 /*SAVE_FILE_TYPE_NORMAL*/, 0);
    *modePtr = savedMode;
    std::string fullPath = GetSyncSaveFullPath();
    FILE* f = std::fopen(fullPath.c_str(), "rb");
    if (!f) {
        CoopLog("CoopSaveLoad: saveGame rc=%d but file missing at %s", rc, fullPath.c_str());
        g_statusText = "Save failed (file missing)";
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    std::vector<uint8_t> bytes;
    if (sz > 0) {
        bytes.resize(static_cast<size_t>(sz));
        std::fread(bytes.data(), 1, bytes.size(), f);
    }
    std::fclose(f);

    uint32_t crc = ComputeCrc32(bytes.data(), bytes.size());
    g_completedSaves++;
    g_txSaveFrame = curFrame;
    char msg[128];
    std::snprintf(msg, sizeof(msg), "Saved @f=%u (%uB CRC=%08X)", curFrame, static_cast<unsigned>(bytes.size()), crc);
    g_statusText = msg;
    CoopLog("CoopSaveLoad: Host saved %s rc=%d size=%zu bytes crc=0x%08X @frame=%u",
            fullPath.c_str(), rc, bytes.size(), crc, curFrame);
    return !bytes.empty();
}

bool StartHostTransfer() {
    std::string fullPath = GetSyncSaveFullPath();
    FILE* f = std::fopen(fullPath.c_str(), "rb");
    if (!f) {
        CoopLog("CoopSaveLoad: Cannot load — %s does not exist", fullPath.c_str());
        g_statusText = "No coop_sync.sav found";
        return false;
    }
    std::fseek(f, 0, SEEK_END);
    long sz = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 8 * 1024 * 1024) {
        std::fclose(f);
        g_statusText = "Invalid save file size";
        return false;
    }
    g_txBytes.resize(static_cast<size_t>(sz));
    std::fread(g_txBytes.data(), 1, g_txBytes.size(), f);
    std::fclose(f);

    g_txTransferId++;
    g_txCrc32 = ComputeCrc32(g_txBytes.data(), g_txBytes.size());
    g_txTotalChunks = static_cast<uint32_t>((g_txBytes.size() + kChunkPayloadMax - 1) / kChunkPayloadMax);
    g_txNextChunk = 0;
    std::memset(g_txReadySlots, 0, sizeof(g_txReadySlots));
    g_txReadySlots[0] = true;
    g_txActive = true;
    g_txStartTick = GetTickCount();
    g_txLastBurstTick = 0;

    CoopLog("CoopSaveLoad: Host starting transfer id=%u size=%zu chunks=%u crc=0x%08X (peers=%d)",
            g_txTransferId, g_txBytes.size(), g_txTotalChunks, g_txCrc32, GetConnectedPeerCount());
    g_statusText = "Transferring save to peers...";
    return true;
}

void SendHostSaveBurst() {
    if (!g_txActive) return;
    DWORD now = GetTickCount();
    if (now - g_txLastBurstTick < 12) return;
    g_txLastBurstTick = now;

    // Send header at start of each pass
    if (g_txNextChunk == 0) {
        SaveHdrPacket hdr{};
        hdr.magic = kCoopSidebandMagic;
        hdr.version = 1;
        hdr.type = kPktType_SaveHdr;
        hdr.transferId = g_txTransferId;
        hdr.totalBytes = static_cast<uint32_t>(g_txBytes.size());
        hdr.totalChunks = g_txTotalChunks;
        hdr.fileCrc32 = g_txCrc32;
        hdr.saveFrame = g_txSaveFrame;
        CoopSideband_SendToAll(&hdr, static_cast<int>(sizeof(hdr)));
    }

    // Send up to 32 chunks per tick for fast ~2-second transfer of 4 MB .sav files
    for (int k = 0; k < 32 && g_txTotalChunks > 0; ++k) {
        uint32_t idx = g_txNextChunk % g_txTotalChunks;
        size_t off = static_cast<size_t>(idx) * kChunkPayloadMax;
        size_t rem = g_txBytes.size() - off;
        uint16_t clen = static_cast<uint16_t>(rem > kChunkPayloadMax ? kChunkPayloadMax : rem);

        SaveChunkPacket cp{};
        cp.magic = kCoopSidebandMagic;
        cp.version = 1;
        cp.type = kPktType_SaveChunk;
        cp.chunkLen = clen;
        cp.transferId = g_txTransferId;
        cp.chunkIdx = idx;
        std::memcpy(cp.data, g_txBytes.data() + off, clen);

        int pktSize = static_cast<int>(offsetof(SaveChunkPacket, data) + clen);
        CoopSideband_SendToAll(&cp, pktSize);
        g_txNextChunk++;
        if (g_txNextChunk >= g_txTotalChunks) {
            g_txNextChunk = 0; // loop gently until all guests ACK
            break;
        }
    }
}

bool PerformSynchronizedLoad(void* gameLogic, uint32_t curFrame) {
    void* gameState = *reinterpret_cast<void**>(gen108::kPtr_TheGameState);
    if (!gameState || !gameLogic) return false;

    void* savedNet = *reinterpret_cast<void**>(gen108::kPtr_TheNetwork);
    void* savedGameInfo = *reinterpret_cast<void**>(0x0096D8AC); // TheGameInfo (LAN/MP game info)
    int savedMode = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(gameLogic) + gen108::kOff_GameLogic_GameMode);
    uint32_t savedNetFrame = curFrame;

    CoopLog("CoopSaveLoad: Executing synchronized load of %s @frame=%u (slot=%d net=%p gameInfo=%p mode=%d)",
            kSyncSaveFile, curFrame, CoopCore_GetLocalSlot(), savedNet, savedGameInfo, savedMode);

    g_inCoopLoadGame = true;
    // Protect TheNetwork & TheGameInfo from deletion inside GameEngine::reset(),
    // and use SP load path (mode=0) so MultiplayerLoadScreen does not dereference TheGameInfo.
    *reinterpret_cast<void**>(gen108::kPtr_TheNetwork) = nullptr;
    *reinterpret_cast<void**>(0x0096D8AC) = nullptr;
    *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(gameLogic) + gen108::kOff_GameLogic_GameMode) = 0;

    AvailableGameInfoArg info{};
    using FnAsciiAssign = void(__thiscall*)(void*, const char*);
    using FnLoadGame = int(__thiscall*)(void* gs, AvailableGameInfoArg arg);
    reinterpret_cast<FnAsciiAssign>(gen108::kFn_AsciiString_Assign)(&info.filenameAscii, kSyncSaveFile);
    info.saveFileType = 1; // calls clearGameData(0) cleanly before xferLoad

    int rc = reinterpret_cast<FnLoadGame>(gen108::kFn_GameState_LoadGame)(gameState, info);

    // Restore live co-op network session, GameInfo & lockstep continuity
    *reinterpret_cast<void**>(gen108::kPtr_TheNetwork) = savedNet;
    *reinterpret_cast<void**>(0x0096D8AC) = savedGameInfo;
    *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(gameLogic) + gen108::kOff_GameLogic_GameMode) = savedMode;
    uint32_t loadedFrame = *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(gameLogic) + gen108::kOff_GameLogic_Frame);

    if (loadedFrame > savedNetFrame + 60 && savedNet) {
        // Cross-session resume (loaded save is far ahead of fresh lobby frame):
        // keep loadedFrame so saved unit/script timers stay accurate, and re-sync ConnectionManager.
        void* connMgr = *reinterpret_cast<void**>(reinterpret_cast<uint8_t*>(savedNet) + gen108::kOff_Network_ConnMgr);
        int runAhead = *reinterpret_cast<int*>(reinterpret_cast<uint8_t*>(savedNet) + gen108::kOff_Network_RunAhead);
        if (runAhead < 2) runAhead = 10;
        if (connMgr) {
            using FnDestroyFrames = void(__thiscall*)(void*);
            using FnZeroFrames = void(__thiscall*)(void*, uint32_t, uint32_t);
            reinterpret_cast<FnDestroyFrames>(gen108::kFn_ConnMgr_DestroyFrames)(connMgr);
            reinterpret_cast<FnZeroFrames>(gen108::kFn_ConnMgr_ZeroFrames)(connMgr, loadedFrame, static_cast<uint32_t>(runAhead));
        }
        *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(savedNet) + gen108::kOff_Network_LastFrame) = loadedFrame > 0 ? loadedFrame - 1 : 0;
        *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(savedNet) + gen108::kOff_Network_LastExecFrame) = loadedFrame + static_cast<uint32_t>(runAhead);
        savedNetFrame = loadedFrame;
    } else {
        // In-session quickload: keep live lockstep frame continuous with zero packet disruption
        *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(gameLogic) + gen108::kOff_GameLogic_Frame) = savedNetFrame;
    }

    g_inCoopLoadGame = false;
    CoopAi_ResetForNewGame();

    if (rc == 0) {
        g_completedLoads++;
        char msg[128];
        std::snprintf(msg, sizeof(msg), "Loaded OK @f=%u (savFrame=%u)", savedNetFrame, loadedFrame);
        g_statusText = msg;
        CoopLog("CoopSaveLoad: Synchronized load SUCCEEDED rc=%d (savFrame=%u -> netFrame=%u, net=%p)",
                rc, loadedFrame, savedNetFrame, savedNet);
        return true;
    } else {
        char msg[96];
        std::snprintf(msg, sizeof(msg), "Load failed rc=%d", rc);
        g_statusText = msg;
        CoopLog("CoopSaveLoad: Synchronized load FAILED rc=%d", rc);
        return false;
    }
}

void SendGuestAck() {
    SaveAckPacket ack{};
    ack.magic = kCoopSidebandMagic;
    ack.version = 1;
    ack.type = kPktType_SaveAck;
    ack.status = 1;
    ack.transferId = g_rxTransferId;
    ack.fileCrc32 = g_rxExpectedCrc;
    ack.guestSlot = CoopCore_GetLocalSlot();
    CoopSideband_SendToAll(&ack, static_cast<int>(sizeof(ack)));
}

} // namespace

bool CoopSaveLoad_IsLoading() {
    return g_inCoopLoadGame;
}

const char* CoopSaveLoad_GetStatusText() {
    return g_statusText.c_str();
}

void CoopSaveLoad_RequestSave() {
    if (!IsCoopMatchActive()) {
        g_statusText = "Start a co-op match first";
        return;
    }
    if (CoopCore_GetLocalSlot() != 0) {
        g_statusText = "Only Host can save co-op";
        return;
    }
    g_pendingSaveRequest = true;
    g_statusText = "Saving at next frame...";
}

void CoopSaveLoad_RequestLoad() {
    if (!IsCoopMatchActive()) {
        g_statusText = "Start a co-op match first";
        return;
    }
    if (CoopCore_GetLocalSlot() != 0) {
        g_statusText = "Only Host can load co-op";
        return;
    }
    g_pendingLoadRequest = true;
    g_statusText = "Preparing co-op load...";
}

bool CoopSaveLoad_HasSyncSave() {
    std::string p = GetSyncSaveFullPath();
    if (p.empty()) return false;
    DWORD attr = GetFileAttributesA(p.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool CoopSaveLoad_GetLastSaveInfo(std::wstring& outSummary) {
    std::string p = GetSyncSaveFullPath();
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (p.empty() || !GetFileAttributesExA(p.c_str(), GetFileExInfoStandard, &fad)) {
        outSummary = L"Нет кооп-сохранения (начнётся текущая миссия)";
        return false;
    }
    SYSTEMTIME utc{}, loc{};
    FileTimeToSystemTime(&fad.ftLastWriteTime, &utc);
    SystemTimeToTzSpecificLocalTime(nullptr, &utc, &loc);
    double mb = static_cast<double>(fad.nFileSizeLow) / (1024.0 * 1024.0);
    wchar_t buf[160];
    std::swprintf(buf, sizeof(buf) / sizeof(buf[0]),
                  L"coop_sync.sav (%02u.%02u %02u:%02u, %.1f МБ)",
                  loc.wDay, loc.wMonth, loc.wHour, loc.wMinute, mb);
    outSummary = buf;
    return true;
}

void CoopSaveLoad_ScheduleAutoContinue() {
    g_autoContinueScheduled = true;
    CoopLog("CoopSaveLoad: Auto-continue scheduled (will load coop_sync.sav once match reaches frame 30)");
}

void CoopSaveLoad_ResetForNewGame() {
    g_pendingSaveRequest = false;
    g_pendingLoadRequest = false;
    g_txActive = false;
    g_rxReady = false;
    g_execLoadScheduled = false;
    g_testSaveSent = false;
    g_testLoadSent = false;
}

void CoopSaveLoad_HandlePacket(const uint8_t* data, int len, uint32_t senderIpHost) {
    (void)senderIpHost;
    if (!data || len < 8) return;
    uint8_t pktType = data[5];

    if (pktType == kPktType_SaveHdr && len >= static_cast<int>(sizeof(SaveHdrPacket))) {
        if (CoopCore_GetLocalSlot() == 0) return; // Host ignores own header
        SaveHdrPacket hdr{};
        std::memcpy(&hdr, data, sizeof(hdr));
        if (hdr.totalBytes == 0 || hdr.totalBytes > 8 * 1024 * 1024 || hdr.totalChunks == 0) return;

        if (hdr.transferId != g_rxTransferId) {
            g_rxTransferId = hdr.transferId;
            g_rxTotalBytes = hdr.totalBytes;
            g_rxTotalChunks = hdr.totalChunks;
            g_rxExpectedCrc = hdr.fileCrc32;
            g_rxSaveFrame = hdr.saveFrame;
            g_rxBuf.assign(hdr.totalBytes, 0);
            g_rxChunkMask.assign(hdr.totalChunks, 0);
            g_rxChunksGot = 0;
            g_rxReady = false;
            CoopLog("CoopSaveLoad: Guest receiving transfer id=%u (%u bytes, %u chunks, crc=0x%08X)",
                    hdr.transferId, hdr.totalBytes, hdr.totalChunks, hdr.fileCrc32);
            g_statusText = "Receiving save from Host...";
        } else if (g_rxReady) {
            SendGuestAck();
        }
    } else if (pktType == kPktType_SaveChunk && len > static_cast<int>(offsetof(SaveChunkPacket, data))) {
        if (CoopCore_GetLocalSlot() == 0) return;
        SaveChunkPacket cp{};
        int copySz = len < static_cast<int>(sizeof(cp)) ? len : static_cast<int>(sizeof(cp));
        std::memcpy(&cp, data, copySz);
        if (cp.transferId != g_rxTransferId || g_rxReady || cp.chunkIdx >= g_rxTotalChunks) return;
        if (cp.chunkLen > kChunkPayloadMax) return;
        size_t off = static_cast<size_t>(cp.chunkIdx) * kChunkPayloadMax;
        if (off + cp.chunkLen > g_rxBuf.size()) return;

        if (!g_rxChunkMask[cp.chunkIdx]) {
            std::memcpy(g_rxBuf.data() + off, cp.data, cp.chunkLen);
            g_rxChunkMask[cp.chunkIdx] = 1;
            g_rxChunksGot++;

            if (g_rxChunksGot == g_rxTotalChunks) {
                uint32_t actualCrc = ComputeCrc32(g_rxBuf.data(), g_rxBuf.size());
                if (actualCrc == g_rxExpectedCrc) {
                    std::string fullPath = GetSyncSaveFullPath();
                    FILE* f = std::fopen(fullPath.c_str(), "wb");
                    if (f) {
                        std::fwrite(g_rxBuf.data(), 1, g_rxBuf.size(), f);
                        std::fclose(f);
                        g_rxReady = true;
                        g_rxLastAckTick = GetTickCount();
                        SendGuestAck();
                        CoopLog("CoopSaveLoad: Guest wrote %s (%zu bytes, crc=0x%08X OK) -> sent READY ACK",
                                fullPath.c_str(), g_rxBuf.size(), actualCrc);
                        g_statusText = "Save received, waiting sync...";
                    }
                } else {
                    CoopLog("CoopSaveLoad: Guest CRC mismatch (got 0x%08X expected 0x%08X), resetting",
                            actualCrc, g_rxExpectedCrc);
                    g_rxTransferId = 0;
                }
            }
        }
    } else if (pktType == kPktType_SaveAck && len >= static_cast<int>(sizeof(SaveAckPacket))) {
        if (CoopCore_GetLocalSlot() != 0 || !g_txActive) return;
        SaveAckPacket ack{};
        std::memcpy(&ack, data, sizeof(ack));
        if (ack.transferId == g_txTransferId && ack.fileCrc32 == g_txCrc32 &&
            ack.status == 1 && ack.guestSlot > 0 && ack.guestSlot < 8) {
            if (!g_txReadySlots[ack.guestSlot]) {
                g_txReadySlots[ack.guestSlot] = true;
                CoopLog("CoopSaveLoad: Host received READY ACK from slot=%d (transfer=%u)",
                        ack.guestSlot, ack.transferId);
            }
        }
    } else if (pktType == kPktType_ExecLoad && len >= static_cast<int>(sizeof(ExecLoadPacket))) {
        ExecLoadPacket el{};
        std::memcpy(&el, data, sizeof(el));
        if (CoopCore_GetLocalSlot() != 0 && g_rxReady && el.fileCrc32 == g_rxExpectedCrc) {
            if (!g_execLoadScheduled || g_execLoadTransferId != el.transferId) {
                g_execLoadScheduled = true;
                g_execLoadTransferId = el.transferId;
                g_execLoadTargetFrame = el.targetFrame;
                g_execLoadCrc32 = el.fileCrc32;
                CoopLog("CoopSaveLoad: Guest scheduled synchronized load for targetFrame=%u (transfer=%u)",
                        el.targetFrame, el.transferId);
            }
        }
    }
}

void CoopSaveLoad_OnLogicFrame(void* gameLogic, uint32_t curFrame) {
    if (!IsCoopMatchActive() || !gameLogic) return;

    // Automated roundtrip test (Host saves at frame 120, then triggers load at frame 155)
    static int testSaveLoad = -1;
    if (testSaveLoad < 0) {
        const char* e = std::getenv("GENERALS_COOP_TEST_SAVELOAD");
        testSaveLoad = (e && e[0] == '1') ? 1 : 0;
    }
    if (testSaveLoad == 1 && CoopCore_GetLocalSlot() == 0) {
        if (!g_testSaveSent && curFrame >= 120) {
            g_testSaveSent = true;
            CoopSaveLoad_RequestSave();
        }
        if (g_testSaveSent && !g_testLoadSent && g_completedSaves > 0 && curFrame >= 155) {
            g_testLoadSent = true;
            CoopSaveLoad_RequestLoad();
        }
    }

    // Auto-continue from Co-op Hub ("Продолжить" button)
    if (g_autoContinueScheduled && CoopCore_GetLocalSlot() == 0 && curFrame >= 30) {
        g_autoContinueScheduled = false;
        if (CoopSaveLoad_HasSyncSave()) {
            CoopLog("CoopSaveLoad: Auto-continue triggering synchronized load @frame=%u", curFrame);
            CoopSaveLoad_RequestLoad();
        }
    }

    // 1. Handle pending Save on Host
    if (g_pendingSaveRequest && CoopCore_GetLocalSlot() == 0) {
        g_pendingSaveRequest = false;
        PerformLocalSave(gameLogic, curFrame);
    }

    // 2. Handle pending Load start on Host
    if (g_pendingLoadRequest && CoopCore_GetLocalSlot() == 0) {
        g_pendingLoadRequest = false;
        if (StartHostTransfer()) {
            if (GetConnectedPeerCount() <= 1) {
                g_txActive = false;
                g_execLoadScheduled = true;
                g_execLoadTransferId = g_txTransferId;
                g_execLoadTargetFrame = curFrame + 2;
                g_execLoadCrc32 = g_txCrc32;
            }
        }
    }

    // 3. Host transfer pump + schedule ExecLoad once all guests ACK
    if (g_txActive && CoopCore_GetLocalSlot() == 0) {
        if (AreAllGuestsReady()) {
            g_txActive = false;
            uint32_t targetFrame = curFrame + 25;
            g_execLoadScheduled = true;
            g_execLoadTransferId = g_txTransferId;
            g_execLoadTargetFrame = targetFrame;
            g_execLoadCrc32 = g_txCrc32;

            ExecLoadPacket el{};
            el.magic = kCoopSidebandMagic;
            el.version = 1;
            el.type = kPktType_ExecLoad;
            el.transferId = g_txTransferId;
            el.targetFrame = targetFrame;
            el.fileCrc32 = g_txCrc32;
            el.saveFrame = g_txSaveFrame;
            // Send 3 copies for UDP reliability
            for (int r = 0; r < 3; ++r) {
                CoopSideband_SendToAll(&el, static_cast<int>(sizeof(el)));
            }
            CoopLog("CoopSaveLoad: All peers READY -> broadcast ExecLoad targetFrame=%u (curFrame=%u)",
                    targetFrame, curFrame);
        } else {
            SendHostSaveBurst();
            if (GetTickCount() - g_txStartTick > 20000) {
                CoopLog("CoopSaveLoad: Transfer timed out waiting for guest ACK");
                g_txActive = false;
                g_statusText = "Transfer timed out";
            }
        }
    }

    // Re-send ExecLoad gently while approaching targetFrame (Host)
    if (g_execLoadScheduled && CoopCore_GetLocalSlot() == 0 && curFrame < g_execLoadTargetFrame) {
        if ((g_execLoadTargetFrame - curFrame) % 5 == 0) {
            ExecLoadPacket el{};
            el.magic = kCoopSidebandMagic;
            el.version = 1;
            el.type = kPktType_ExecLoad;
            el.transferId = g_execLoadTransferId;
            el.targetFrame = g_execLoadTargetFrame;
            el.fileCrc32 = g_execLoadCrc32;
            el.saveFrame = g_txSaveFrame;
            CoopSideband_SendToAll(&el, static_cast<int>(sizeof(el)));
        }
    }

    // Re-send Guest ACK periodically until ExecLoad arrives
    if (g_rxReady && !g_execLoadScheduled && CoopCore_GetLocalSlot() != 0) {
        DWORD now = GetTickCount();
        if (now - g_rxLastAckTick > 250) {
            g_rxLastAckTick = now;
            SendGuestAck();
        }
    }

    // 4. Execute synchronized load at exact targetFrame on ALL peers!
    if (g_execLoadScheduled && curFrame >= g_execLoadTargetFrame) {
        g_execLoadScheduled = false;
        g_rxReady = false;
        PerformSynchronizedLoad(gameLogic, curFrame);
    }
}
