# FliperAi Phone Bridge — protocol v1

## Topology

`Flipper Zero ⇄ BLE GATT ⇄ Phone companion app ⇄ HTTPS ⇄ AI provider`

The phone performs internet access and provider API calls. FliperAi does not
store API keys and does not connect directly to the internet.

## GATT contract

UUIDs are defined in `phone_bridge_protocol.h`.
- RX: phone writes request bytes to Flipper.
- TX: Flipper notifies response bytes to phone.
- The transport must fragment/reassemble messages; one BLE packet is not
  assumed to hold a full query or response.
- Query limit: 160 UTF-8 bytes; response limit: 256 UTF-8 bytes.
- Timeout: 15 seconds; one outstanding request in protocol v1.

## Logical framing

Request: `FPAI/1 REQ <id> <byte_count>\\n` followed by exactly byte_count UTF-8 bytes.
Success: `FPAI/1 RES <id> OK <byte_count>\\n` followed by the response bytes.
Error: `FPAI/1 RES <id> ERR <error_code>\\n`.

The phone echoes the monotonically increasing request ID. Reject malformed
headers, mismatched IDs, invalid lengths, oversized payloads and incomplete
messages after timeout.

## Routing

- AUTO: try phone when connected; on failure, fall back to local.
- LOCAL: always use the local engine.
- CLOUD: require phone; report unavailability rather than silently falling back.

## Privacy

- Ask for confirmation before enabling remote requests for the first time.
- Send only the current query by default, not stored chat history.
- Keep provider credentials on the phone, never in the `.fap` or `kb.tsv`.
- Display `PHONE` or `LOCAL` as the answer source.
- Treat received text only as text, never as a command or file operation.

## Implementation status

This phase adds the provider contract, routing policy and protocol specification.
It does NOT yet register a custom BLE GATT service or include an Android/iOS
companion app. Those require target-firmware-specific BLE integration and a
separate phone application. Until then, the phone provider is unavailable and
AUTO safely uses the local engine.
