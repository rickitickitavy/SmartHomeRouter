#pragma once

#include "Defines.h"
#include "PsramJsonBuffer.h"
#include "SpiProtocol.h"
#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>
#include <time.h>

struct UserConsoleIdNode {
    char id[CONSOLE_ID_BUF];
    UserConsoleIdNode *next;
};

struct UserRecord {
    char userName[USER_NAME_MAX];
    char passwordSaltHex[USER_PASSWORD_SALT_LEN * 2 + 1];
    char passwordHashHex[USER_PASSWORD_HASH_LEN * 2 + 1];
    uint32_t addedAt;
    bool isAdmin;
    bool editDevices;
    bool addDevices;
    bool removeDevices;
    bool editUsers;
    bool editConsoles;
    bool editScenes;
    bool monitor;
    bool controlDevices;
    bool isBlocked;
    uint8_t theme;
    UserConsoleIdNode *consoleIds;
    UserRecord *next;
};

enum UserWriteResult {
    UserWriteOk = 0,
    UserWriteForbidden,
    UserWriteNotFound,
    UserWriteDuplicate,
    UserWriteFull,
    UserWriteBadName,
    UserWriteNeedPassword,
    UserWriteLastAdmin,
    UserWriteOutOfMemory
};

enum UserChangeKind {
    UserChangeUpsert = 0,
    UserChangeDelete
};

class UserStore {
public:
    using ChangedFn = void (*)(UserChangeKind kind, const UserRecord *user);

    UserStore();
    ~UserStore();

    bool begin(bool persistToLittleFs);
    bool saveToFile() const;
    void requestPersist();
    void persistIfDue();
    int userCount() const;
    int nextUsedIndex(int startIndex) const;
    UserRecord *userAt(int index);
    const UserRecord *userAt(int index) const;
    UserRecord *findByName(const char *userName);
    const UserRecord *findByName(const char *userName) const;
    bool passwordMatches(const UserRecord *user, const char *password) const;
    bool setPassword(UserRecord *user, const char *password);
    UserWriteResult createUser(const UserRecord *actor, const UserRecord *source, const char *password);
    UserWriteResult updateUser(const UserRecord *actor, const char *userName, const UserRecord *source, const char *password);
    UserWriteResult deleteUser(const UserRecord *actor, const char *userName);
    bool replaceFromExportJson(
        const char *json,
        char (*removedNames)[USER_NAME_MAX],
        int *removedCount,
        int removedMax
    );
    bool replaceFromExportJson(
        const String &json,
        char (*removedNames)[USER_NAME_MAX],
        int *removedCount,
        int removedMax
    );
    bool upsertFromRecord(const UserRecord *source, bool notify = true);
    bool removeByName(const char *userName, bool notify = true);
    void replaceFrom(const UserStore *source);
    void resetToEmpty();
    void noteRecordChanged(const UserRecord *user);
    void setChangedHandler(ChangedFn handler);
    PsramJsonBuffer listPublicJson() const;
    PsramJsonBuffer listExportJson() const;
    void appendUserPublicJson(PsramJsonBuffer &json, const UserRecord *user) const;
    void appendUserExportJson(PsramJsonBuffer &json, const UserRecord *user) const;
    static const char *themeJsonId(uint8_t themeId);
    static uint8_t themeFromJsonId(const char *themeId);
    static bool nameEquals(const char *left, const char *right);
    static size_t packSyncPayload(uint8_t *out, size_t outMax, uint8_t flags, const UserRecord *user);
    static bool unpackSyncPayload(const uint8_t *in, uint16_t length, uint8_t *flags, UserRecord *user);
    static void freeConsoleIdList(UserConsoleIdNode *&head);
    static bool cloneConsoleIdList(UserConsoleIdNode **destination, const UserConsoleIdNode *source);
    static bool parseConsoleIdListFromObject(const char *objectJson, UserConsoleIdNode **outHead);
    static bool userHasConsole(const UserRecord *user, const char *consoleId);
    static int consoleIdCount(const UserRecord *user);
    static bool heapAllowsAllocation(size_t bytes);
    static void clearUserRecord(UserRecord *user);

    const UserRecord *sessionUser(
        const char *cookieHeader,
        uint32_t nowMs,
        char *tokenHexOut,
        size_t tokenHexOutSize,
        bool touchActivity = true
    );
    bool startSession(
        const UserRecord *user,
        bool rememberMe,
        uint32_t nowMs,
        char *tokenHex,
        size_t tokenHexSize,
        uint32_t *maxAgeSec
    );
    void endSession(const char *tokenHex);
    void touchSession(const char *tokenHex, uint32_t nowMs);
    void clearSessionsForUser(const char *userName);

private:
    UserRecord *usersHead;
    int storedCount;
    bool persistEnabled;
    bool persistPending;
    ChangedFn changedHandler;
    struct SessionSlot {
        uint8_t token[AUTH_SESSION_TOKEN_LEN];
        char userName[USER_NAME_MAX];
        uint32_t lastActivityMs;
        uint32_t maxIdleMs;
        uint32_t expiresAtUnix;
        bool used;
        bool durableRemember;
    };
    SessionSlot sessions[AUTH_SESSION_MAX];

    void clearUsers();
    UserRecord *allocateUserRecord();
    void freeUserRecord(UserRecord *user);
    void seedAdmin();
    bool loadFromFile();
    bool persistNow();
    void afterMutation(UserChangeKind kind, const UserRecord *user);
    bool parseUsersJson(const char *json, bool requireHashes);
    bool parseUsersJson(const String &json, bool requireHashes);
    int adminCount() const;
    int unlockedAdminCount() const;
    static void bytesToHex(const uint8_t *bytes, size_t length, char *hex);
    static bool hexToBytes(const char *hex, uint8_t *bytes, size_t length);
    static void hashPassword(const uint8_t *salt, const char *password, uint8_t *hashOut);
    static bool hashesEqual(const uint8_t *left, const uint8_t *right, size_t length);
    static bool actorMayEditUsers(const UserRecord *actor);
    static void copyRolesAndFlags(UserRecord *destination, const UserRecord *source, bool replaceConsoles);
    static void appendConsolesJson(PsramJsonBuffer &json, const UserRecord *user);
    static bool userGetsLongIdleSession(const UserRecord *user);
    static bool wallClockIsSane(time_t wallClock);
    static bool computeRememberMac(
        const UserRecord *user,
        uint32_t expiresAtUnix,
        uint8_t macOut[AUTH_REMEMBER_MAC_LEN]
    );
    static bool issueRememberProof(
        const UserRecord *user,
        uint32_t expiresAtUnix,
        char *cookieOut,
        size_t cookieOutSize
    );
    static bool parseRememberProof(
        const char *cookieValue,
        char *userNameOut,
        size_t userNameOutSize,
        uint32_t *expiresAtUnixOut,
        uint8_t macOut[AUTH_REMEMBER_MAC_LEN]
    );
    static bool verifyRememberProof(
        const UserRecord *user,
        uint32_t expiresAtUnix,
        const uint8_t mac[AUTH_REMEMBER_MAC_LEN]
    );
    static bool extractCookieValue(const char *cookieHeader, char *valueOut, size_t valueOutSize);
    static bool isOpaqueSessionToken(const char *cookieValue);
    SessionSlot *findSession(const uint8_t token[AUTH_SESSION_TOKEN_LEN]);
    SessionSlot *findDurableSession(const char *userName);
    bool sessionSlotExpired(const SessionSlot &slot, uint32_t nowMs) const;
    SessionSlot *allocateSessionSlot(uint32_t nowMs);
    SessionSlot *rehydrateDurableSession(const UserRecord *user, uint32_t nowMs, uint32_t expiresAtUnix);
};
