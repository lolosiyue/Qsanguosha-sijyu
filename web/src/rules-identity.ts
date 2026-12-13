import { isObject, type JsonObject } from "./protocol";

export const RULES_BRIDGE_SCHEMA = 3;
const hash = /^[0-9a-f]{64}$/;
const hashKeys = ["bundle_id", "code_id", "cpp_hash", "card_registry_hash", "lua_hash", "bindings_abi"];

export function canonical(value: unknown): string {
  if (Array.isArray(value)) return `[${value.map(canonical).join(",")}]`;
  if (value !== null && typeof value === "object") {
    const object = value as Record<string, unknown>;
    return `{${Object.keys(object).sort().map(key => `${JSON.stringify(key)}:${canonical(object[key])}`).join(",")}}`;
  }
  return JSON.stringify(value);
}

export function isRulesIdentity(value: unknown): value is JsonObject {
  return isObject(value) && canonical(value).length <= 32768
    && value.schema_version === 1 && value.protocol_version === 2
    && Number.isSafeInteger(value.bridge_schema) && Number(value.bridge_schema) > 0
    && typeof value.ruleset === "string" && value.ruleset.length > 0
    && typeof value.content_profile === "string" && value.content_profile.length > 0
    && hashKeys.every(key => typeof value[key] === "string" && hash.test(value[key] as string))
    && Array.isArray(value.packages) && value.packages.length > 0 && value.packages.length <= 512
    && value.packages.every(name => typeof name === "string" && name.length > 0)
    && new Set(value.packages).size === value.packages.length
    && isObject(value.interaction_schemas) && Object.keys(value.interaction_schemas).length > 0
    && Object.keys(value.interaction_schemas).length <= 256
    && Object.entries(value.interaction_schemas).every(([key, digest]) => key.length > 0
      && typeof digest === "string" && hash.test(digest));
}

const K = new Uint32Array([
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
  0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
  0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
  0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
  0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
  0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2]);
const W = new Uint32Array(64);

function sha256Block(h: Uint32Array, src: Uint8Array, at: number): void {
  for (let i = 0; i < 16; i++, at += 4) W[i] = src[at] << 24 | src[at + 1] << 16 | src[at + 2] << 8 | src[at + 3];
  for (let i = 16; i < 64; i++) {
    const x = W[i - 15], y = W[i - 2];
    W[i] = W[i - 16] + (((x >>> 7) | (x << 25)) ^ ((x >>> 18) | (x << 14)) ^ (x >>> 3))
      + W[i - 7] + (((y >>> 17) | (y << 15)) ^ ((y >>> 19) | (y << 13)) ^ (y >>> 10));
  }
  let a = h[0], b = h[1], c = h[2], d = h[3], e = h[4], f = h[5], g = h[6], k = h[7];
  for (let i = 0; i < 64; i++) {
    const t1 = k + (((e >>> 6) | (e << 26)) ^ ((e >>> 11) | (e << 21)) ^ ((e >>> 25) | (e << 7)))
      + ((e & f) ^ (~e & g)) + K[i] + W[i];
    const t2 = (((a >>> 2) | (a << 30)) ^ ((a >>> 13) | (a << 19)) ^ ((a >>> 22) | (a << 10)))
      + ((a & b) ^ (a & c) ^ (b & c));
    k = g; g = f; f = e; e = (d + t1) | 0; d = c; c = b; b = a; a = (t1 + t2) | 0;
  }
  h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += k;
}

function sha256Software(bytes: Uint8Array): string {
  const h = new Uint32Array([0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19]);
  const full = bytes.length - bytes.length % 64;
  for (let at = 0; at < full; at += 64) sha256Block(h, bytes, at);
  const tail = new Uint8Array(bytes.length - full < 56 ? 64 : 128);
  tail.set(bytes.subarray(full));
  tail[bytes.length - full] = 0x80;
  const view = new DataView(tail.buffer);
  view.setUint32(tail.length - 8, Math.floor(bytes.length / 0x20000000));
  view.setUint32(tail.length - 4, (bytes.length << 3) >>> 0);
  for (let at = 0; at < tail.length; at += 64) sha256Block(h, tail, at);
  return [...h].map(value => value.toString(16).padStart(8, "0")).join("");
}

export async function sha256(bytes: Uint8Array): Promise<string> {
  // Plain-HTTP LAN origins are not secure contexts and have no crypto.subtle,
  // so they hash in software.
  if (!globalThis.crypto?.subtle) return sha256Software(bytes);
  const owned = new Uint8Array(bytes.byteLength);
  owned.set(bytes);
  const digest = await crypto.subtle.digest("SHA-256", owned.buffer);
  return [...new Uint8Array(digest)].map(value => value.toString(16).padStart(2, "0")).join("");
}

export async function verifyNativeIdentity(value: unknown): Promise<JsonObject> {
  // The server can reject its content before it has a valid identity to seal.
  if (isObject(value) && value.error_code === "rules_content_unsupported")
    throw new Error("rules_content_unsupported");
  if (!isRulesIdentity(value)) throw new Error("rules_identity_invalid");
  const unsigned = { ...value };
  delete unsigned.bundle_id;
  if (await sha256(new TextEncoder().encode(`qsan-rules-bundle-v1\0${canonical(unsigned)}`)) !== value.bundle_id)
    throw new Error("rules_identity_invalid");
  const code = { protocol_version: value.protocol_version, bridge_schema: value.bridge_schema,
    cpp_hash: value.cpp_hash, bindings_abi: value.bindings_abi,
    interaction_schemas: value.interaction_schemas };
  if (await sha256(new TextEncoder().encode(`qsan-rules-code-v1\0${canonical(code)}`)) !== value.code_id)
    throw new Error("rules_identity_invalid");
  if (value.content_profile !== "declared-v2") throw new Error("rules_content_unsupported");
  if (value.bridge_schema !== RULES_BRIDGE_SCHEMA) throw new Error("rules_reload_required");
  return value;
}

export function rulesCompatibilityError(server: unknown, client: unknown): string {
  if (isObject(server) && server.error_code === "rules_content_unsupported") return "rules_content_unsupported";
  if (!isRulesIdentity(server) || !isRulesIdentity(client)) return "rules_reload_required";
  if (server.content_profile !== "declared-v2" || client.content_profile !== server.content_profile)
    return "rules_content_unsupported";
  const supported = client.interaction_schemas as JsonObject;
  if (Object.entries(server.interaction_schemas as JsonObject).some(([key, value]) => supported[key] !== value))
    return "rules_interaction_unsupported";
  if (server.code_id !== client.code_id)
    return "rules_version_mismatch";
  return canonical(server) === canonical(client) ? "" : "rules_version_mismatch";
}

export function rulesErrorMessage(code: string): string {
  if (code.includes("rules_content_unsupported") || code.includes("rules_interaction_unsupported"))
    return "此内容包不受支持；请使用服务器支持的规则套件。";
  if (code.includes("rules_version_mismatch")) return "规则版本不相符；请更新至与服务器相同的版本。";
  if (/rules_(reload_required|identity_required|identity_invalid)/.test(code))
    return "需要重新加载；请刷新页面以加载配对的规则套件。";
  return code;
}

// Deployment metadata binds artifacts, not trust. Callers provide only files
// fetched from the fixed controlled /rules/ location, never server-supplied URLs.
export async function verifyDeployment(value: unknown, files: Record<string, Uint8Array>): Promise<void> {
  if (!isObject(value) || value.schema_version !== 1 || value.bridge_schema !== RULES_BRIDGE_SCHEMA
      || !isObject(value.files) || canonical(Object.keys(value.files).sort()) !== canonical(Object.keys(files).sort()))
    throw new Error("rules_reload_required");
  for (const [name, bytes] of Object.entries(files)) {
    if (value.files[name] !== await sha256(bytes)) throw new Error("rules_reload_required");
  }
}

// Pin the complete deployment even when a replacement has a valid manifest
// and the same bridge version. An old compiled Web loader must still reload.
export async function verifyDeploymentBundle(bytes: Uint8Array, expectedId: string,
    files: Record<string, Uint8Array>): Promise<void> {
  if (!expectedId || await sha256(bytes) !== expectedId) throw new Error("rules_reload_required");
  let manifest: unknown;
  try { manifest = JSON.parse(new TextDecoder("utf-8", { fatal: true }).decode(bytes)); }
  catch { throw new Error("rules_reload_required"); }
  await verifyDeployment(manifest, files);
}
