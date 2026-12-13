// Verified rules artifacts kept across visits. HTTP caches drop entries this large,
// and the Cache API needs a secure context; IndexedDB works in a Worker on plain HTTP.
// Every failure is a miss: the caller then downloads as if nothing were stored.
export type StoredArtifact = "wasm" | "mjs";

const DATABASE = "qsan-rules";
const STORE = "artifacts";
const READ_TIMEOUT_MS = 3000;
const ARTIFACTS: readonly StoredArtifact[] = ["wasm", "mjs"];

let database: Promise<IDBDatabase | null> | undefined;

function openStore(): Promise<IDBDatabase | null> {
  database ??= new Promise<IDBDatabase | null>(resolve => {
    if (typeof indexedDB === "undefined") {
      resolve(null);
      return;
    }
    const request = indexedDB.open(DATABASE, 1);
    request.onupgradeneeded = () => request.result.createObjectStore(STORE);
    request.onsuccess = () => {
      const db = request.result;
      db.onversionchange = () => db.close();
      resolve(db);
    };
    request.onerror = () => resolve(null);
    request.onblocked = () => resolve(null);
  }).catch(() => null);
  return database;
}

// Keys are [artifact, deploymentId], so a lookup never reads another deployment's bytes.
function storeKey(name: StoredArtifact, deploymentId: string): IDBValidKey {
  return [name, deploymentId];
}

export function readStoredArtifacts(deploymentId: string): Promise<Partial<Record<StoredArtifact, Uint8Array>>> {
  return new Promise(resolve => {
    let transaction: IDBTransaction | undefined;
    let settled = false;
    const finish = (found: Partial<Record<StoredArtifact, Uint8Array>>): void => {
      if (settled) return;
      settled = true;
      clearTimeout(timer);
      resolve(found);
    };
    const timer = setTimeout(() => {
      try { transaction?.abort(); } catch { /* Already finished. */ }
      finish({});
    }, READ_TIMEOUT_MS);
    void openStore().then(db => {
      if (!db || settled) {
        finish({});
        return;
      }
      const found: Partial<Record<StoredArtifact, Uint8Array>> = {};
      transaction = db.transaction(STORE, "readonly");
      const store = transaction.objectStore(STORE);
      for (const name of ARTIFACTS) {
        const request = store.get(storeKey(name, deploymentId));
        request.onsuccess = () => {
          const value: unknown = request.result;
          const record = value !== null && typeof value === "object" ? value as Record<string, unknown> : {};
          if (record.deploymentId === deploymentId && record.bytes instanceof ArrayBuffer)
            found[name] = new Uint8Array(record.bytes);
        };
      }
      transaction.oncomplete = () => finish(found);
      transaction.onabort = () => finish({});
    }).catch(() => finish({}));
  });
}

// Not awaited: the connect never waits for, or fails because of, this write.
export function storeArtifact(name: StoredArtifact, deploymentId: string, bytes: ArrayBuffer): void {
  void openStore().then(db => {
    if (!db) return;
    const store = db.transaction(STORE, "readwrite").objectStore(STORE);
    // At most one record per artifact: drop every other deployment's bytes in the same transaction.
    store.delete(IDBKeyRange.bound([name], [name, []]));
    store.put({ deploymentId, bytes }, storeKey(name, deploymentId));
  }).catch(() => { /* Quota, private mode or a closing database: stay on the network path. */ });
}

export function deleteStoredArtifact(name: StoredArtifact, deploymentId: string): void {
  void openStore().then(db => {
    db?.transaction(STORE, "readwrite").objectStore(STORE).delete(storeKey(name, deploymentId));
  }).catch(() => { /* A later verified download replaces the record anyway. */ });
}
