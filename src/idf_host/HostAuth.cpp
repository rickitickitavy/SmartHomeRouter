#include "HostAuth.h"

#if defined(BOARD_ROLE_HOST)

#include "Defines.h"
#include "HostProductApi.h"
#include "UserStore.h"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include <string.h>
#include <time.h>

static uint32_t nowMs(void) {
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

void hostAuthBegin(void) {
    // Sessions live in UserStore (Arduino WebConsole parity).
}

bool hostAuthLogin(
    const char *userName,
    const char *password,
    bool rememberMe,
    char *tokenHexOut,
    size_t tokenHexOutSize,
    uint32_t *maxAgeSecOut
) {
    if (userName == nullptr || password == nullptr || tokenHexOut == nullptr || tokenHexOutSize < 8) {
        return false;
    }

    UserStore *users = hostProductUserStore();
    if (users == nullptr) {
        return false;
    }
    const UserRecord *user = users->findByName(userName);
    if (user == nullptr || user->isBlocked || !users->passwordMatches(user, password)) {
        return false;
    }
    return users->startSession(
        user,
        rememberMe,
        nowMs(),
        tokenHexOut,
        tokenHexOutSize,
        maxAgeSecOut
    );
}

void hostAuthLogout(const char *tokenHex) {
    UserStore *users = hostProductUserStore();
    if (users == nullptr) {
        return;
    }
    users->endSession(tokenHex);
}

void hostAuthClearSessionsForUser(const char *userName) {
    UserStore *users = hostProductUserStore();
    if (users == nullptr) {
        return;
    }
    users->clearSessionsForUser(userName);
}

bool hostAuthSessionUser(
    const char *cookieHeader,
    char *userNameOut,
    size_t userNameOutSize,
    bool *isAdminOut,
    bool touchActivity
) {
    if (userNameOut != nullptr && userNameOutSize > 0) {
        userNameOut[0] = '\0';
    }
    if (isAdminOut != nullptr) {
        *isAdminOut = false;
    }
    UserStore *users = hostProductUserStore();
    if (users == nullptr) {
        return false;
    }
    const UserRecord *user =
        users->sessionUser(cookieHeader, nowMs(), nullptr, 0, touchActivity);
    if (user == nullptr) {
        return false;
    }
    if (userNameOut != nullptr && userNameOutSize > 0) {
        strncpy(userNameOut, user->userName, userNameOutSize - 1);
        userNameOut[userNameOutSize - 1] = '\0';
    }
    if (isAdminOut != nullptr) {
        *isAdminOut = user->isAdmin;
    }
    return true;
}

#endif
