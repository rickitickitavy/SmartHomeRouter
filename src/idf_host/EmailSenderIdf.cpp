#include "EmailSender.h"

#if defined(BOARD_ROLE_HOST)

#include "HostServices.h"
#include "HostSmtp.h"
#include "Logger.h"
#include "SettingsManager.h"

#include <string.h>

// IDF host adapter: EmailSender API for AutomationEngine / product code.
// SMTP send + account check run through HostSmtp / HostServices (smtp-send path).

EmailSender::EmailSender(SettingsManager *settingsManagerIn)
    : settingsManager(settingsManagerIn) {
}

bool EmailSender::isConfigured(SettingsManager *manager) {
    if (manager == nullptr) {
        return hostSmtpIsConfigured();
    }
    return SettingsManager::isEmailConfigured(manager->getSettings()->email);
}

bool EmailSender::enqueue(
    const char *receivers,
    const char *theme,
    const char *body,
    const JpegPart *jpegParts,
    int jpegCount
) {
    HostSmtpJpegPart parts[AUTOMATION_EMAIL_CAMERA_ATTACHES_MAX];
    memset(parts, 0, sizeof(parts));
    const int bounded =
        jpegCount < 0 ? 0
                      : (jpegCount > AUTOMATION_EMAIL_CAMERA_ATTACHES_MAX
                             ? AUTOMATION_EMAIL_CAMERA_ATTACHES_MAX
                             : jpegCount);
    for (int i = 0; i < bounded; i++) {
        parts[i].data = jpegParts[i].data;
        parts[i].size = jpegParts[i].size;
    }
    return hostSmtpEnqueueTo(
        receivers,
        theme != nullptr ? theme : "",
        body != nullptr ? body : "",
        bounded > 0 ? parts : nullptr,
        bounded
    );
}

bool EmailSender::enqueue(
    const char *receivers,
    const char *theme,
    const char *body,
    uint8_t *jpegPsramOwned,
    size_t jpegSize
) {
    if (jpegPsramOwned == nullptr || jpegSize == 0) {
        return enqueue(receivers, theme, body, nullptr, 0);
    }
    JpegPart part;
    part.data = jpegPsramOwned;
    part.size = jpegSize;
    return enqueue(receivers, theme, body, &part, 1);
}

void EmailSender::requestAccountCheck() {
    if (!isConfigured(settingsManager)) {
        accountCheckState = AccountCheckState::NeverChecked;
        lastCheckMs = 0;
        return;
    }
    accountCheckRequested = true;
    runAccountCheckIfNeeded();
}

void EmailSender::tick() {
    if (!isConfigured(settingsManager) || settingsManager == nullptr) {
        return;
    }
    const EmailSettings &emailSettings = settingsManager->getSettings()->email;
    const uint32_t intervalMs =
        (uint32_t)emailSettings.checkAccountIntervalMin * 60UL * 1000UL;
    if (intervalMs == 0) {
        return;
    }
    const uint32_t now = millis();
    if (lastIntervalCheckMs == 0) {
        lastIntervalCheckMs = now;
        return;
    }
    if ((now - lastIntervalCheckMs) >= intervalMs) {
        lastIntervalCheckMs = now;
        accountCheckRequested = true;
        runAccountCheckIfNeeded();
    }
}

const char *EmailSender::accountStatusText() const {
    if (!isConfigured(settingsManager)) {
        return "not configured";
    }
    if ((sendInFlight || hostSmtpQueueDepth() > 0) && accountCheckState == AccountCheckState::Ok) {
        return "configured/sending";
    }
    if (accountCheckState == AccountCheckState::Ok) {
        return "configured";
    }
    if (accountCheckState == AccountCheckState::NeverChecked) {
        return "configured";
    }
    return "configured/fails";
}

bool EmailSender::hasAccountCheckResult() const {
    return lastCheckMs != 0 || hostSmtpHasAccountCheckResult();
}

uint32_t EmailSender::secondsSinceLastCheck() const {
    if (lastCheckMs != 0) {
        return (millis() - lastCheckMs) / 1000UL;
    }
    return hostSmtpSecondsSinceLastCheck();
}

uint32_t EmailSender::emailsSent() const {
    return hostSmtpEmailsSent();
}

uint32_t EmailSender::emailsInQueue() const {
    return (uint32_t)hostSmtpQueueDepth();
}

bool EmailSender::ensureWorkerRunning() {
    return true;
}

bool EmailSender::hasPendingWork() const {
    return accountCheckRequested || hostSmtpQueueDepth() > 0;
}

void EmailSender::workerEntry(void * /*argument*/) {}

void EmailSender::workerLoop() {}

void EmailSender::sendJob(const EmailJob & /*job*/) {}

bool EmailSender::connectAccountCheck() {
    if (settingsManager == nullptr || !isConfigured(settingsManager)) {
        return false;
    }
    char error[192] = {};
    return hostSmtpAccountCheck(settingsManager->getSettings()->email, error, sizeof(error));
}

void EmailSender::runAccountCheckIfNeeded() {
    if (!accountCheckRequested) {
        return;
    }
    accountCheckRequested = false;
    if (!isConfigured(settingsManager)) {
        accountCheckState = AccountCheckState::NeverChecked;
        lastCheckMs = 0;
        return;
    }
    const bool ok = hostSmtpRequestAccountCheck();
    lastCheckMs = millis();
    lastIntervalCheckMs = lastCheckMs;
    accountCheckState = ok ? AccountCheckState::Ok : AccountCheckState::Failed;
}

char *EmailSender::duplicatePsramString(const char * /*source*/, size_t /*maxLength*/) {
    return nullptr;
}

void EmailSender::freeJob(EmailJob * /*job*/) {}

#endif
