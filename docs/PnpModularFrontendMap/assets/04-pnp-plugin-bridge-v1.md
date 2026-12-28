# `window.pnpPlugin` v1 — Sandboxed Plugin Page Bridge Contract

> Normative contract for [PnpModularFrontendMap](../map.md) ticket [11](../tickets/11-orca-bidirectional-plugin-pages.md).
> Shared verbatim by Orca's `wxWebView` host (`PnpPluginPageDialog`) and future sandboxed
> `<iframe>` hosts (`pnp-web`). Implemented in `src/slic3r/GUI/PnpPluginBridge.{hpp,cpp}`
> (`pnp_plugin_build_bridge_script`, `pnp_plan_config_patch`, `pnp_execute_config_patch`).

## Version

`window.pnpPlugin.version` is the string `"1"`. The bridge object is frozen
(`Object.freeze`) and installed at document start before any plugin page script runs.
Bump the version only on breaking changes; additive methods/fields keep `"1"`.

## Surface

```ts
interface PnpPluginBridgeV1 {
  readonly version: "1";

  /** Existing read-only backend page-data call. Resolves with the raw JSON string
   *  returned by `pnp_cli plugin page-data` for a manifest-declared page. */
  pageData(pageId: string, request?: unknown): Promise<string>;

  /** Read current config values. `keys` omitted/null -> all active non-internal
   *  registered PnP keys; otherwise an array of key names (any known active
   *  non-internal config key, including Orca host keys). Resolves with
   *  `{ [key]: value }`. Rejects for unknown/inactive/internal keys. */
  getConfig(keys?: string[] | null): Promise<Record<string, unknown>>;

  /** Propose a schema-validated config patch `{ [key]: newValue }`. Resolves with
   *  `{ applied, rejected, user_cancelled }` for every well-formed request, even
   *  when individual keys are rejected or a cross-module confirmation is declined.
   *  Rejects only for transport/audit errors, malformed patch shapes, or a
   *  disabled plugin bundle. */
  proposeConfigPatch(patch: Record<string, unknown>): Promise<PnpPatchResult>;

  /** Subscribe to host config-change broadcasts. Returns an unsubscribe function. */
  onConfigChanged(callback: (event: PnpConfigChangedEvent) => void): () => void;
}
```

### Message wire format (page -> host)

The injected script JSON-serializes every request as a message string:

| Method | Message |
|---|---|
| `pageData(pageId, request)` | `{"type":"pnp_page_data","id":<n>,"pageId":"...","request":"<string>"}` |
| `getConfig(keys?)` | `{"type":"pnp_get_config","id":<n>,"keys":<string[]\|null>}` |
| `proposeConfigPatch(patch)` | `{"type":"pnp_propose_config_patch","id":<n>,"patch":{...}}` |

Transport selection (`post`):

1. `window.wx.postMessage(messageString)` — `wxWebView` on Windows/macOS.
2. `window.chrome.webview.postMessage(messageString)` — WebView2 fallback.
3. `window.parent.postMessage({ __pnpPluginBridge: true, message: messageString }, "*")`
   — sandboxed `<iframe>` (pnp-web). The parent host replies to the iframe `contentWindow` with:

```json
{ "source": "pnp-plugin-host", "type": "pnp_plugin_resolve", "id": 1, "ok": true, "payload": {} }
```

and for config-change broadcasts:

```json
{ "source": "pnp-plugin-host", "type": "pnp_plugin_config_changed", "event": { "changes": [] } }
```

The iframe script only accepts messages whose `event.source === window.parent`.

### Host -> page resolution

`wxWebView` hosts resolve promises with `WebView::RunScript`:

```js
window.__pnpPluginResolve(id, ok, payload);
window.__pnpPluginConfigChanged(event);
```

`ok === true` resolves the pending promise with `payload`; `ok === false` rejects with
`new Error(payload)`. For `pageData`, the payload is a string; for `getConfig` and
`proposeConfigPatch`, the host passes a JSON value (object) directly.

## `proposeConfigPatch` result

```ts
interface PnpPatchResult {
  applied: Array<{ key: string; old_value: unknown; new_value: unknown; owner: string }>;
  rejected: Array<{ key: string; code: string; reason: string }>;
  user_cancelled: Array<{ key: string; old_value: unknown; new_value: unknown; owner: string }>;
}
```

### Validation (before any mutation)

Every key in the patch is validated against the live Canonical Schema /
`PnpConfigKeyRegistry` (`print_config_def` + active dynamic PnP registry metadata):

| Rejection `code` | When |
|---|---|
| `unknown_key` | key is not declared in the live config schema |
| `inactive_key` | key belongs to a disabled/uninstalled module |
| `internal_key` | `internal: true` host/module key (never readable or patchable) |
| `invalid_type` | JSON type does not match the declared option type |
| `out_of_range` | number outside `[min, max]`, non-finite, or not representable |
| `invalid_enum` | string not present in the declared enum domain |
| `unsupported_type` | option type not safe to patch from pages |
| `apply_failed` | validated value failed to apply to the live preset |
| `invalid_patch` | patch itself is not a JSON object |

Supported patch value JSON shapes: `bool` -> boolean; `int` -> JSON integer;
`float`/`percent` -> JSON number; `float_or_percent` -> number or `"N%"` string;
`string` -> string; `enum` -> declared enum string; `float-list`/`percent-list` ->
array of numbers; `int-list` -> array of integers; `string-list` -> array of strings;
`bool-list` -> array of booleans.

Zero invalid keys in a patch still means the whole patch is validated first: `applied`
only contains keys that passed every check.

### Ownership tiers

- **Own module** (`owner === calling plugin module id`): valid keys apply directly
  (`plan.direct`). No user prompt.
- **Cross-module or host** (`owner !== plugin module id`, including Orca built-in keys
  and `host[]` keys): valid keys are collected in `plan.needs_confirmation`. The host
  shows an explicit modal listing every diff as
  `key: old_value -> new_value  (owner: module)` before applying. Confirming moves
  them to `applied`; cancelling moves them to `user_cancelled` (they are not applied).
- A mixed patch applies its own-module keys directly and gates only the cross/host
  keys. Rejected keys are reported in `rejected` and never prompt or mutate.

### Mutation path

Applied values are written into the target edited preset config
(`Preset::TYPE_PRINT` / `TYPE_FILAMENT` / `TYPE_PRINTER`, chosen by the key's schema
scope) through the normal Orca settings-tab mutation path: dirty flags, preset combo
labels, revert/undo buttons, modified-state colours, the project dirty flag and the
active settings controls refresh immediately. Each accepted key is broadcast to every
open plugin page via `onConfigChanged`:

```ts
interface PnpConfigChangedEvent {
  source_plugin_id: string;
  changes: Array<{ key: string; old_value: unknown; new_value: unknown; owner: string }>;
}
```

## Security invariants

- **Per-plugin isolated origin (WebView2)**: each plugin's bundle directory is mapped to
  `https://<sanitized-plugin-id>.pnp-plugin.local/` where `<sanitized-plugin-id>` keeps
  `[a-z0-9.-]`, lowercases, replaces other runs with `-`, trims empty/edge labels and
  falls back to `plugin`. Different plugins never share an origin.
- **Strict CSP**: `default-src 'none'; script-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; connect-src 'none'`.
  The host injects the CSP meta tag if the page omitted it; `connect-src 'none'` blocks
  all network exfiltration.
- **Off-origin navigation veto**: only `about:blank` and URLs under the plugin's own
  allowed origin are navigated; traversal (`..`), backslashes, control characters and
  any external origin are vetoed.
- **Live audit before dispatch**: every `pageData`, `getConfig` and
  `proposeConfigPatch` message re-inspects the bundle and re-verifies
  `.pnp-audit.json` SHA-256 digests before doing any work; a `Modified`/`Invalid`
  bundle is refused and the JS promise rejects.
- **Mandatory page declaration**: `pageData` only accepts page names declared in the
  manifest `[[pages]]`; `getConfig`/`proposeConfigPatch` are bound to the current
  plugin's module id for ownership classification.
