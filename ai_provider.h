#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define AI_PROVIDER_QUERY_MAX 160
#define AI_PROVIDER_RESPONSE_MAX 256

typedef enum { AiProviderModeAuto=0, AiProviderModeLocal, AiProviderModeCloud } AiProviderMode;
typedef enum { AiProviderSourceNone=0, AiProviderSourceLocal, AiProviderSourcePhone } AiProviderSource;
typedef enum { AiProviderStatusOk=0, AiProviderStatusUnavailable, AiProviderStatusTimeout, AiProviderStatusProtocolError, AiProviderStatusResponseTooLarge, AiProviderStatusFailed } AiProviderStatus;

typedef struct {
    AiProviderStatus (*request)(void* context, const char* query, char* response, size_t response_capacity);
    void* context;
} AiProvider;

typedef struct {
    AiProviderMode mode;
    AiProvider local;
    AiProvider phone;
    AiProviderSource last_source;
} AiProviderRouter;

static inline void ai_provider_router_init(AiProviderRouter* router, AiProvider local_provider, AiProvider phone_provider) {
    if(!router) return;
    router->mode = AiProviderModeAuto;
    router->local = local_provider;
    router->phone = phone_provider;
    router->last_source = AiProviderSourceNone;
}

/* AUTO: phone first, then local fallback. CLOUD never silently falls back. */
static inline AiProviderStatus ai_provider_router_request(AiProviderRouter* router, const char* query, char* response, size_t response_capacity) {
    if(!router || !query || !response || response_capacity == 0) return AiProviderStatusFailed;
    response[0] = '\0';
    router->last_source = AiProviderSourceNone;
    if(router->mode != AiProviderModeLocal && router->phone.request) {
        AiProviderStatus status = router->phone.request(router->phone.context, query, response, response_capacity);
        if(status == AiProviderStatusOk && response[0] != '\0') {
            router->last_source = AiProviderSourcePhone;
            return AiProviderStatusOk;
        }
        response[0] = '\0';
        if(router->mode == AiProviderModeCloud) return status;
    } else if(router->mode == AiProviderModeCloud) {
        return AiProviderStatusUnavailable;
    }
    if(!router->local.request) return AiProviderStatusUnavailable;
    AiProviderStatus status = router->local.request(router->local.context, query, response, response_capacity);
    if(status == AiProviderStatusOk && response[0] != '\0') {
        router->last_source = AiProviderSourceLocal;
        return AiProviderStatusOk;
    }
    response[0] = '\0';
    return status;
}
