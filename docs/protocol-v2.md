# Protocol V2 production contract

## Status

Protocol V2 is the only production protocol. The first TCP frame and every
subsequent frame use the V2 JSON-object envelope. There is no capability
negotiation, runtime codec switch, V1 fallback, `Packet` facade, or mixed-version
connection state.

The production inventory contains exactly 145 registered flows. Every flow has
a schema-versioned typed-object payload, a parser, an encoder, replay policy,
correlation policy, and producer/consumer evidence. The generated source of truth
is [`artifacts/protocol-v2-flow-matrix.json`](../artifacts/protocol-v2-flow-matrix.json).

## Envelope

```json
{
  "v": 2,
  "type": "request",
  "source": "room",
  "destination": "client",
  "message_id": "42",
  "reply_to": "21",
  "command": 37,
  "payload": {
    "schema_version": 1
  }
}
```

| Field | Wire type | Contract |
|---|---|---|
| `v` | integer | Exactly `2` |
| `type` | string enum | `request`, `reply`, or `notification` |
| `source` / `destination` | string enum | `room`, `lobby`, or `client` |
| `message_id` | decimal string | Canonical positive full-range `quint64` |
| `reply_to` | decimal string | Required only for replies; exact request correlation |
| `command` | integer | Registered `S_COMMAND_*` identity |
| `payload` | object | Required; contains a positive integral `schema_version` |

The codec accepts a positive payload schema version; the production registry
then enforces the exact version and fields for the selected flow. Unknown flows,
wrong directions, missing fields, wrong scalar types, unknown enum values,
positional arrays, scalar payloads, and malformed nested objects are rejected.
There is no restoration of a legacy wire shape after decode.

## Typed payload boundary

Wire payloads never use:

- positional application arrays;
- delimiter-packed lists such as `a+b`;
- Base64 wrappers for ordinary text;
- generic `data` or compatibility-wrapper fields;
- sentinel values such as `-1` for cancellation.

Existing gameplay APIs may still construct domain values internally. The room
boundary converts them once into their registered named object before Replay or
TCP delivery. The client keeps the validated typed object during dispatch.

All 29 production interactions, including `S_COMMAND_QML_INTERACT`, use direct
typed request and reply schemas. Cancellation is represented by named boolean
discriminators such as `cancelled` or `has_value`; QML is not a legacy adapter.
The generated interaction matrix is
[`artifacts/client-core-interaction-matrix.json`](../artifacts/client-core-interaction-matrix.json).
The TUI registry contract still rejects an interaction without a registered
presenter; the per-flow classification table it used to publish was dropped
because keeping it current cost more than it caught.

## Framing and errors

Newline framing is external to the codec and applies only to TCP.
A TCP frame is at most 4 MiB (4,194,304 encoded bytes); over-limit or
unterminated over-limit input closes the connection. CRLF is accepted at
the TCP framing boundary.

The dedicated server and GUI embedded server also listen for WebSocket
clients on a separate port (default 9528), except the Windows XP Qt 5.6.3
legacy build, which is TCP-only. Each WebSocket text frame
carries one encoded Protocol V2 JSON object; the gateway does not wrap
the object in a newline. Binary frames, empty frames, frames larger than
4 MiB UTF-8 bytes, and frames that contain CR or LF are rejected. JSON
payload nesting is capped at 128.
Non-finite numbers, unsupported Qt metatypes, and integers outside the JSON-safe
payload range are rejected.

The first lobby notification (`SERVER_HELLO`, command `CHECK_VERSION`) keeps
schema 1. Its optional boolean `firebase_auth_required` reflects the server's
`FirebaseAuthEnabled` setting. When required, the server can also send four
optional public strings, `firebase_api_key`, `firebase_auth_domain`,
`firebase_google_client_id` and `firebase_project_id`. The Google client ID
can differ between TCP and WebSocket. No OAuth secret or private key belongs
in Hello. Older clients can ignore the extra fields. Nonempty client overrides
take precedence per field. The server enforces its own project and login
policy on every signup, including reconnects.

- `false` skips login and omits `firebase_id_token`, even with saved credentials.
- `true` requires a Firebase ID token in schema 2 SIGNUP. The desktop GUI and
  Web client use credentials for the selected endpoint or offer Google and
  email. The email screen supports password login and registration. If built-in
  login is unavailable it offers manual ID token entry instead. While waiting
  for user input they close the socket to avoid the 30-second signup timeout,
  then reconnect and check the new Hello before sending SIGNUP.
- If absent, clients without credentials try ordinary signup first. A correlated
  rejection with `firebase_token_required` triggers login and a fresh connection.
  This keeps older open servers prompt-free and supports older protected servers.

Send tokens only to trusted endpoints. Native GUI login requires `localhost`
or `127.0.0.1`. Web login requires WSS or loopback WS, and the email/password
form requires a secure page context. Refresh tokens stay on the client.

`SignupRequestPayload` is schema 2. Native GUI and TUI omit `room_id` and join
`current` as before. Schema 1 without `room_id` remains accepted. A present
`room_id` must be a non-negative integer and selects that waiting room; unknown,
finished, started, or full rooms are rejected and do not create a new seat.

Decode is transactional: a failed decode does not mutate the output message.
An encode failure returns an empty byte array and a diagnostic.

## Replay

New recordings contain the same validated Protocol V2 objects in Replay V2
JSON Lines. Replay V1 and headerless recordings are rejected. Replay playback,
timeline, perspective switching, and player takeover remain supported. TUI has
no Replay implementation and is intentionally outside this contract. See
[`replay-v2.md`](replay-v2.md).

```text
Replay in qsanguosha_tui: Permanently Unsupported
Protocol V1: Unsupported
GUI dependencies in qsanguosha_tui: Forbidden
```

## Retired designs

The following designs are not part of production and carry no compatibility
guarantee. Their standalone marker files were removed on 2026-09-12; this
section is the authoritative tombstone.

- **Protocol V1**: the legacy codec, message adapter, `Packet` facade, array
  envelope and wire compatibility guarantees were removed by the V2 breaking
  cutover. Old clients and Protocol V1 recordings are rejected; no downgrade or
  converter is provided.
- **Runtime protocol switch**: `S_COMMAND_PROTOCOL_SWITCH`, OFFER/ACK/COMMIT
  states and per-connection active/preferred-version branches were removed. A
  connection starts and remains on Protocol V2.
- **Capability negotiation**: there is no advertisement, selection, fallback,
  or mixed V1/V2 room behavior; both endpoints require Protocol V2 from the
  first TCP frame. W2 rules-bundle metadata rides the existing V2 Hello/Signup
  with mandatory verification on WebSocket and does not revive version
  selection or fallback (see
  [`rules-bundle-identity.md`](rules-bundle-identity.md)).
