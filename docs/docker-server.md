# Docker Dedicated Server

The Docker image contains only the Linux dedicated server and its immutable
Lua/extension runtime. It uses an Ubuntu 24.04 builder and a separate minimal
Ubuntu 24.04 runtime stage.

## Docker Compose

The checked-in [`compose.yaml`](../compose.yaml) builds the image, publishes TCP
port 9527 and WebSocket port 9528, bind-mounts the Docker configuration read-only, and keeps writable
state in a named volume:

```bash
docker compose up -d
docker compose logs -f
docker compose stop
```

Compose uses `restart: unless-stopped` and allows 45 seconds for the server's
graceful shutdown path.

## Direct Docker usage

Build the runtime image and prepare an editable configuration:

```bash
docker build -t qsanguosha-server .
cp packaging/docker/server.ini server.ini
```

Run the server:

```bash
docker run -d \
  --name qsanguosha \
  -p 9527:9527 \
  -p 9528:9528 \
  -v qsanguosha-data:/data \
  -v "$PWD/server.ini:/config/server.ini:ro" \
  qsanguosha-server
```

Follow logs and stop it gracefully:

```bash
docker logs -f qsanguosha
docker stop --time 45 qsanguosha
```

The default configuration binds `any-ipv4`, so normal bridge networking works
with `-p 9527:9527 -p 9528:9528`; host networking and privileged mode are not required.

## Filesystem and process contract

- `/opt/qsanguosha/bin/qsanguosha_server` is the immutable server binary.
- `/opt/qsanguosha/lua`, `/opt/qsanguosha/extensions` and `/opt/qsanguosha/lang`
  are bundled immutable runtime resources. Extensions are fetched during the
  image build from `QSAN_EXTENSIONS_REF` (default: latest `main`). A fixed ref
  can be supplied when needed; its extension set must match `extension_names`
  in `lua/config.lua`. Rebuild without cache to refresh a cached fetch layer.
- `/config/server.ini` is the server configuration. The Compose bind mount is
  read-only.
- `/data` is the asset root (`QSAN_ASSET_ROOT`), the working directory and the
  persistent writable state/save volume. Relative legacy writes such as
  `GER.lua` therefore resolve to `/data/GER.lua`.
- `/data/lua`, `/data/extensions` and `/data/lang` are read-only copies of the
  resources under `/opt/qsanguosha`, replaced by the entrypoint on every start
  and tracked by `/data/.qsanguosha-managed-<name>` markers. They are copies
  rather than symlinks because Web signup requires a `declared-v2` rules
  identity, whose content scan rejects symlinks. Volumes created by earlier
  images, which held symlinks here, are migrated automatically. These names are
  reserved: an unmanaged file or directory at one of them stops the container.
- The server image leaves out `lua/chat_config.lua` (GUI chat phrases), the
  unused `lua/lib/sqlite3.lua`, and the standalone `lua/game-state-contract.lua`
  example module, because `lua/config.lua` does not declare them. Production
  managed Room state uses the native `ManagedStateLuaBridge`; the standalone
  module remains available in the source tree.
- `HOME` and `XDG_CONFIG_HOME` also resolve under `/data`, keeping runtime state
  in the persistent volume. Because the asset root is explicit, per-user data
  such as `record/` and AI data lives under `/data/.local/share/QSanguosha`.

The image runs as the dedicated `qsanguosha` account with UID/GID `9527:9527`.
Bind-mounted host data must be writable by that identity. The entrypoint uses
`exec`, leaving `qsanguosha_server` as PID 1. Logs go to stdout/stderr and are
available through `docker logs`; no image-local log file is enabled by default.
`docker stop` sends `SIGTERM` directly to the server's graceful shutdown path.

## Health endpoints

The dedicated server offers authenticated read-only health checks. The Docker
configuration enables them on `127.0.0.1:9530` inside the container, and Compose
publishes only the game ports. For standalone servers, set `HealthPort` and
`HealthToken` in the INI overlay to enable health checks. The default port is
`0`, the default token is empty, and the default bind address is `127.0.0.1`.
Either a zero port or an empty token disables the listener. Use an ASCII token
without whitespace and keep the listener on loopback with plain HTTP.
`--print-config` redacts the token.

- `/health/live` returns HTTP 200 whenever the authenticated health listener answers.
- `/health` and `/health/ready` return HTTP 200 when the game server can accept new
  players and HTTP 503 before it listens, during maintenance, or during shutdown.
- All three JSON routes return the same boolean fields, for example
  `{"live":true,"ready":true,"maintenance":false}`.
- `/status` returns server uptime, game mode, room and player counts, and
  maintenance state. `/status/rooms` and `/status/rooms/` return room summaries
  in a `rooms` array, which can be empty. These routes return HTTP 200 even
  during maintenance or when the game server is not ready.
- `/health/ui` and `/health/ui/` both serve the same HTML page directly. The image
  ships the installed page under `share/qsanguosha/health-ui/` in `/opt/qsanguosha`.
  In a checkout, the server can serve `src/server/health-ui/index.html` from its
  working directory or an ancestor of the executable's directory.
  A missing page or unknown path returns HTTP 404.

All routes accept GET and HEAD. Each requires an `Authorization: Bearer`
header, an `X-Health-Token` header, or HTTP Basic with the token as the
password and any username. Missing or wrong credentials return an empty
HTTP 401 with a Basic challenge. Query parameters cannot supply credentials.

The image health check calls `/health/ready` using the example token
`docker-health-example`. If you change the INI token or port, set the
container environment variables `QSAN_HEALTHCHECK_TOKEN` or
`QSAN_HEALTHCHECK_PORT` to match. If you disable the listener, disable the
image probe with `docker run --no-healthcheck` or Compose
`healthcheck: {disable: true}`.

## Packaging smoke test

Run the same final-image checks used by Docker CI:

```bash
bash tools/ci/docker-server-smoke.sh
```

The smoke test builds the final image, validates `--version` and
`--check-config`, verifies non-root execution and runtime-image hygiene, starts
a published container, performs the version/setup/signup protocol sequence
(requiring the hello to advertise a sealed `declared-v2` rules identity, without
which every Web client is refused),
uses `docker stop` to verify graceful SIGTERM handling, and recreates a
container against the same named volume to verify persistence. Diagnostics are
written to `ci-logs/docker/`.

This first image is x86_64 CI packaging only. It is not published to a registry,
does not claim multi-architecture support, and has no remote management API.

The optional admin listener is container-loopback only. Do not publish its port
or add it to Compose ports or Docker EXPOSE. When enabled it requires Python 3
and libargon2 at runtime. Generate the local PHC value with
`admin-password-hash` in a private terminal and protect the local configuration
so only the server account can read it. On Unix the credential file must be owned
by that account with group and other read/write permissions cleared (e.g. mode
0600). The admin API writes one confirmed key
to normal QSettings for the next start. CLI and overlay-controlled keys are
read-only. The overlay is never written back.
