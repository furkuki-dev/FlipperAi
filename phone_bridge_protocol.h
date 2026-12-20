#pragma once
#include <stdint.h>
#define FLIPER_PHONE_PROTOCOL_VERSION 1
#define FLIPER_PHONE_SERVICE_UUID "8f2f0001-6f5a-4b2c-9d31-464c49504149"
#define FLIPER_PHONE_RX_UUID "8f2f0002-6f5a-4b2c-9d31-464c49504149"
#define FLIPER_PHONE_TX_UUID "8f2f0003-6f5a-4b2c-9d31-464c49504149"
#define FLIPER_PHONE_MAX_QUERY 160
#define FLIPER_PHONE_MAX_RESPONSE 256
#define FLIPER_PHONE_REQUEST_TIMEOUT_MS 15000
/* Logical UTF-8 framing:
 * FPAI/1 REQ <id> <byte_count>\n<payload>
 * FPAI/1 RES <id> OK <byte_count>\n<payload>
 * FPAI/1 RES <id> ERR <error_code>\n
 * BLE transport must fragment/reassemble and validate all lengths.
 */
typedef enum { FliperPhoneErrorNone=0, FliperPhoneErrorNoInternet=1, FliperPhoneErrorProvider=2, FliperPhoneErrorBadRequest=3, FliperPhoneErrorBusy=4 } FliperPhoneError;
