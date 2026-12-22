A provider for AI endpoints the user configures: any number of them, each a base URL, a wire format, a key and the
models it serves. It is a weivel plugin written in C, built as a shared library on weivel/c's layer, that provides
forebay-library's `forebay.provider` contract (`include/forebay/provider.h`), so a proxy reaches every endpoint the way
it reaches any other provider.

## Configuring an endpoint

The `endpoints` setting is a list, read at every request, so a change holds without a restart:

```json
{
  "endpoints": [
    {"id": "groq", "label": "Groq", "baseUrl": "https://api.groq.com/openai/v1", "format": "openai", "models": ["llama-3.1-70b"]},
    {"id": "google", "baseUrl": "https://generativelanguage.googleapis.com/v1beta", "format": "gemini", "models": ["gemini-2.5-pro"]},
    {"id": "local", "baseUrl": "http://localhost:11434/v1", "format": "openai", "models": ["qwen3"]}
  ]
}
```

| member | meaning |
| --- | --- |
| `id` | letters, digits, `.`, `_` and `-`, at most 128. Two ids that differ only by case are one, and the first counts, since each names a file and a secret |
| `label` | what a surface shows, the id when left out |
| `baseUrl` | the API's root with its version, `https`, or `http` on `localhost`, `127.0.0.1` and `[::1]`. No query, no fragment, no password |
| `format` | `openai`, `gemini` or `anthropic` |
| `models` | the upstream's own model ids, at least one. A Gemini model id goes into the url, so it holds only letters, digits, `.`, `_` and `-` |

The setting is an access setting: the host keeps it in the user's access store and refuses a change by the plugin,
because it decides where the plugin may send requests. An endpoint that breaks a rule is skipped, not the whole list;
the `endpoints` action and the log say why.

An endpoint's models are offered as `<id>/<model>`, for example `groq/llama-3.1-70b`. The part before the first slash
picks the endpoint, and the upstream is asked for the rest.

`idle_seconds` (600) is how long an endpoint may send nothing before a request to it is given up. `body_limit_bytes`
(32 MiB) is the most that is read of a whole answer, and of a stream that yields no event.

## Keys

| action | inputs | does |
| --- | --- | --- |
| `set-key` | `endpoint`, `key` | stores the key of a configured endpoint and forgets its cooldown |
| `remove-key` | `endpoint` | removes a key, also one an endpoint no longer configured left behind |
| `endpoints` | | lists each endpoint, whether it has a key, and why one is skipped |

A key is kept in the host's secrets as `endpoint.<id>.key` and never in a setting, a log, a refusal or an answer; a
key an endpoint repeats in its own error body is overwritten with `*` there. A key given as `--input key=...` is
visible in the process list while the action runs. A server that checks no key still needs one set, any text.

## What a request is sent as

| `format` | url | key header | further headers |
| --- | --- | --- | --- |
| `openai` | `<baseUrl>/chat/completions` | `Authorization: Bearer <key>` | |
| `gemini` | `<baseUrl>/models/<model>:generateContent`, streamed `:streamGenerateContent?alt=sse` | `x-goog-api-key: <key>` | |
| `anthropic` | `<baseUrl>/messages` | `x-api-key: <key>` | `anthropic-version: 2023-06-01`, and the client's own `anthropic-beta` |

The Anthropic version stays at 2023-06-01 on purpose: from 2026-10-21 on the Messages API refuses `temperature`, `top_p`
and `top_k`, which clients of the other formats send. No other header of the client goes on. The endpoint's id is the
request's route key, so a route plugin such as `proxy-pool` can keep one proxy per endpoint.

## What it answers

| case | answer |
| --- | --- |
| no slash in the model, an unknown or skipped endpoint, a request the format cannot hold | FAILURE 400, `FOREBAY_REPLY_INVALID_REQUEST` |
| no key, or one no header can carry | FAILURE 401, `FOREBAY_REPLY_API_ERROR`, naming the `set-key` action |
| the endpoint's key is cooling down | FAILURE 429, `FOREBAY_REPLY_RATE_LIMITED`, with the wait until it frees, nothing sent |
| the key's account is disabled in its store | FAILURE 503, `FOREBAY_REPLY_PROVIDER_FAILURE` |
| the endpoint answers anything but 2xx | FAILURE with its status, its body up to the limit, the headers in `src/failure.c`, and the wait those name |
| a 2xx answer that is not in the format or is over the limit | FAILURE 502, `FOREBAY_REPLY_PROVIDER_FAILURE` |
| a setting, the secrets or the accounts cannot be read, the host's `http` refuses, the connection breaks, a cancel | THROWN, saying why |
| otherwise | RESPONSE, or STREAM when the request asks for one |

The provider's own failures are JSON, `{"reply_kind": "<a forebay_reply_kind by its name in reply.h>", "message": "..."}`.
A 429 cools the endpoint's key until the reset its headers name, or for 7.5 seconds without one; a 401 or a 403 for
under a second. Every cooldown answers 429, because routing falls back to a proxy's next provider on a rate limit alone.
A cancel ends the call its token names, and a stream already handed back too, until the stream is released.

Deactivating the plugin cancels every call and stream, answers later calls at once as stopped, and returns once the
calls inside it have. What it had handed back stays valid until its holder releases it.

## Structure

- `src/plugin.c`, `src/plugin_config.c`, `src/plugin_keys.c`: the entry on weivel/c's layer, the settings through
  `weivel.config`, and the methods `custom-provider:keys` behind the actions.
- `src/provider.c`: the contract's operations. `src/serve.c` brings a request to its endpoint, `src/upstream_answer.c`
  brings the answer back, and `src/serving.c` holds what both answer with. `src/reply_stream.c` is a stream being read.
- `src/endpoint_list.c`, `src/endpoint_rules.c`, `src/catalog.c`: the `endpoints` setting, what makes one usable, which
  one serves a model, and the models offered.
- `src/endpoint_keys.c`, `src/endpoint_accounts.c`: an endpoint's key in the secrets, and its cooldown in
  `<plugin folder>/accounts/endpoint.<id>.json` through forebay-library's `accounts`.
- `src/wire_format.c`, `src/upstream_request.c`, `src/failure.c`: the only files that know a vendor: its service, its
  urls and headers, and the headers a reset is read from.
- `src/upstream_call.c`, `src/token_table.c`: one request through the host's `http`, and the running calls by token,
  which deactivation cancels and waits for.

## Building and testing

```
naula siblings
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build --output-on-failure -C Debug
```

`forebay-library` with its nested `library`, and weivel's `core`, `standard`, `libffi` and `c`, `naula` and `download`,
are checked out under `siblings/` at the commits `repo.json` pins. The plugin builds as `custom-provider.plugin` on
every platform, the name `plugin.json`'s `entry` gives.

- `vectors_test` runs every vector under `test/vectors/endpoints`: the endpoint rules, the model lookup, the catalog,
  each format's url and headers, and what a status and its headers say of a key.
- `provider_test`, `stream_test` and `keys_test` call the contract and the actions over a fake `http` and fake secrets,
  with forebay-library's real accounts and wire formats; cancellation runs from a second thread.
- `plugin_test` activates and deactivates the real entry over a context of its own, with calls and streams still held.
- `out_of_memory_test` fails every allocation of every operation, one at a time and from that one on.
- `proof_test` runs through the real host on `spisor/library`'s host proof kit, with a test-only C plugin consuming
  `forebay.provider` and a loopback server standing in for every vendor.
