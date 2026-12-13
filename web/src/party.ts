export interface PartyInfo {
  ws_port: number;
  join_urls: string[];
}

const PARTY_TIMEOUT_MS = 2000;

function isPartyInfo(value: unknown): value is PartyInfo & { schema_version: 1 } {
  if (value === null || typeof value !== "object" || Array.isArray(value)) return false;
  const party = value as Record<string, unknown>;
  return party.schema_version === 1 && Number.isSafeInteger(party.ws_port)
    && Number(party.ws_port) > 0 && Number(party.ws_port) <= 65535
    && Array.isArray(party.join_urls) && party.join_urls.every(url => typeof url === "string" && /^https?:\/\//.test(url));
}

/** The party host's announcement, or null on any other host (including an SPA fallback page). */
export async function loadParty(): Promise<PartyInfo | null> {
  const abort = new AbortController();
  const timer = setTimeout(() => abort.abort(), PARTY_TIMEOUT_MS);
  try {
    const response = await fetch("/party.json", { cache: "no-store", signal: abort.signal });
    if (response.status !== 200) return null;
    const value: unknown = await response.json();
    return isPartyInfo(value) ? { ws_port: value.ws_port, join_urls: [...value.join_urls] } : null;
  } catch {
    return null;
  } finally {
    clearTimeout(timer);
  }
}
