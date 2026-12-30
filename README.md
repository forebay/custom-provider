# custom-provider

Lets forebay use any AI server you add yourself, such as Groq or one on your own computer.

You give each server an address, the message format it speaks (OpenAI's, Gemini's or Anthropic's), its models and a key.
Its models then appear as `<name>/<model>`, for example `groq/llama-3.1-70b`. A server can be paused or removed at any
time, and one that reached its limit is left alone until the limit is over. With several accounts at one server, the next one
answers the same request when one reaches its limit.

**Each server you add receives its key and every prompt you send to it**, so add only one you trust with both.

## Part of

- **spisor** installs and runs plugins for AI tools; its program `spisor-host` is in
  [spisor/library](https://github.com/spisor/library).
- **forebay** is the AI proxy built on it: a loader for each tool, a proxy for each tool, and a connector for each way to reach a provider.
  This is one of those connectors. [forebay-library](https://github.com/forebay/forebay-library) converts between the
  message formats and keeps track of the limits.

## State

Not released, and nobody has it installed yet. The npm package `custom-provider`, its earlier name, belongs to someone else.

## Build and test

You need CMake, a C compiler and [naula](https://github.com/naula/naula), which checks out the other repositories at the
commits `repo.json` names.

```
naula siblings
cmake -S . -B build
cmake --build build --config Debug
ctest --test-dir build --output-on-failure -C Debug
```

## Reference

The rest is for people who work on this repository or build on it.

## What this is

A connector to the AI providers the user adds: any number of them, each a base URL, a wire format, a key and the
models it serves. It is a weivel plugin written in C, built as a shared library on weivel/c's layer, that provides
forebay-library's `forebay.connector` contract (`include/forebay/connector.h`), so a proxy calls it the way it
calls any other connector.

## Services that are ready to pick

`services.json` lists services a user can pick, so that nobody types an address, a format or a model's sizes. It is data
alone: no service has code of its own, and `services.schema.json` says what an entry holds.

**To add one**, add an entry and run `services_test`:

1. Look up its address, format, models, sizes and efforts on the service's own pages, and name each page in `sources` with
   the day you read it. Leave out what no page says: a size that is missing is told to nobody, a wrong one cuts answers off.
2. Say in `notes` what a user should know before giving a key: what is free, what the terms ask for, and what is not certain.
3. Say in `accounts` whether one person may use several. `limited` and `forbidden` are told before a second account is added.
4. Give `modelsAt` where the service lists its models itself, on the host the key goes to anyway, and say where in its answer
   they are. Mark a few good ones, which are chosen to begin with, and stand in when it does not answer. Say in `keyAs` how
   the service documents the key for that address where it is not the way of the format, and `checksKey` where the list is
   answered to a right key alone. Without it the user is told that the first prompt will show whether the key is right.
5. Name in `withoutInputs` what `add` is not to ask for, `efforts` always, since the models say theirs.
6. Say in `whenSilent` what to do when nothing answers, for a service the user runs, such as to start it.

**What a service answers is a stranger's word.** Its models are shown under the service's own name, what it calls them loses
every control and direction character, an id longer than 256 bytes is passed over, and at most
5,000 are offered. All pages together may take 20 seconds, the reading too, each 4 MiB. A list that is longer, or whose
further page fails, is said to be only a part. Only a 401 of an address beneath
the provider's own refuses the key; anything else is told, and the models `services.json` knows are offered.

**A `services.json` that cannot be read takes the picking away and nothing else**: every provider is served as before.

**A later version of the list corrects sizes and efforts, and nothing else.** A provider remembers its entry as `service`, and
a model without a size or efforts of its own has the entry's. The address and the headers are saved with the provider: a key
goes only where its user sent it. When the list has another address by then, the provider says so and what to do.

## Configuring a provider

The `providers` setting is a list, read at every request, so a change holds without a restart:

```json
{
  "providers": [
    {"id": "groq", "label": "Groq", "baseUrl": "https://api.groq.com/openai/v1", "format": "openai", "models": ["llama-3.1-70b"]},
    {"id": "google", "baseUrl": "https://generativelanguage.googleapis.com/v1beta", "format": "gemini", "models": ["gemini-2.5-pro"]},
    {"id": "local", "baseUrl": "http://127.0.0.1:11434/v1", "format": "openai", "context": 64000, "models": ["qwen3", {"id": "llama3.2:1b", "context": 32768, "output": 4096}]}
  ]
}
```

| member | meaning |
| --- | --- |
| `id` | letters, digits, `.`, `_` and `-`, at most 128. Two ids that differ only by case are one, and the first counts, since each names a file and a secret |
| `label` | what a surface shows, the id when left out |
| `baseUrl` | the API's root with its version, `https`, or `http` on `localhost`, `127.0.0.1` and `[::1]` and at an address of your own network, see below. No query, no fragment, no password |
| `format` | `openai-responses`, `openai`, `gemini` or `anthropic`, see below which server needs which |
| `dialect` | left out, or `older` for a server of the `openai` format that knows only its older members, see below |
| `service` | the entry of `services.json` it was added from, which its sizes and efforts are read from; left out for one the user wrote |
| `headers` | what its requests carry beside the format's own headers, at most 8, see below; may be left out |
| `context` | the window, in tokens, of each model that names none of its own; may be left out |
| `output` | the most tokens an answer may have, for each model that names none of its own; may be left out |
| `efforts` | the efforts each model takes that has no list of its own, of `none`, `minimal`, `low`, `medium`, `high`, `xhigh` and `max`, see below; an empty list counts as left out, as the add form saves an empty field; may be left out |
| `sampling` | `true` or `false`, `true` for models of the `openai-responses` format that take `temperature` and `top_p` though they think; left out, those two are sent only beside an effort of `none`, since OpenAI's models refuse them, and the log says so |
| `models` | the upstream's own models, at least one, each its id or `{"id": ..., "context": ..., "output": ..., "efforts": [...], "sampling": ...}` with what is its own. A Gemini model id goes into the url, so it holds only letters, digits, `.`, `_` and `-` |

**Which format a server needs:**

- `openai-responses` for OpenAI itself. Its models from GPT-5.4 on think and use tools together only this way, and Claude
  Code always sends tools.
- `openai` for nearly every other server that calls itself OpenAI compatible, such as Ollama, vLLM or Mistral. One that
  documents a `/responses` path takes either; what it does with thinking there is its own.
- `gemini` for Google, `anthropic` for Anthropic and for a server compatible with it.

**Say which efforts a model takes, and the one chosen in the application reaches it.** Every vendor has its own
selection and refuses any other word, so an effort is sent only where the list says it may be: the chosen one, else the
next lower one the model takes, else its least. With `["low", "high"]`, `max` is asked for as `high` and `medium` as
`low`. Thinking that is turned off is asked for as `none`, or as the least where the model has no `none`. **Without a list
no effort is sent**, and the log says so once a model, except in the `anthropic` format, where it goes out as chosen. A
model with an empty list takes none, and nothing is said of it. The vendor's page of the model names its efforts.

```json
{"id": "quark", "baseUrl": "https://api.quark.example/v1", "format": "openai-responses", "efforts": ["low", "medium", "high"], "models": ["large", {"id": "small", "efforts": []}]}
```

**Headers a service asks for.** Each is `{"name", "value"}`, sent as it is, or `{"name", "from"}`: then it takes the value of
the first header in `from` that the application sent, and is left out when it sent none. So a service that wants a header of
its own for each conversation gets the application's. None may be one that carries a key or a login, by a name with `key`, `token`, `auth`,
`secret`, `cookie`, `password` or `credential` in it or one the format itself sends, neither as `name` nor in
`from`, since the application's login is for its own server alone. They are saved with the provider, and no later version of
`services.json` changes them.

```json
{"id": "quark", "baseUrl": "https://api.quark.example/v1", "format": "openai", "headers": [{"name": "user-agent", "value": "forebay"}, {"name": "x-quark-session", "from": ["x-claude-code-session-id"]}], "models": ["large"]}
```

**Say each model's window.** A client is told it and shortens a conversation before it is full; nothing asks the server
for it. A model without one is offered without one, never with an invented size: what a client is then told is assumed
outside this plugin, 200,000 tokens for Claude Code and OpenCode, so a smaller model is overfilled.

**Say what a model writes at most, and it is never asked for more**: with an `output` a larger maximum is lowered to it in
every format, and a request naming none gets it, since a vendor may refuse a maximum past the model's own and Claude
Code asks for 32,000 whatever the model. The log says so once a model. A thinking budget counts inside the maximum, so
it is lowered in proportion, for Anthropic to no less than the 1,024 tokens its API takes; with an `output` that leaves
no room for those the request goes out without thinking. Without an `output` the maximum goes out as it was asked.

A size is a whole number from 1 to 100,000,000. A provider with any other, or with a member the table does not name,
is skipped, the problem naming its place, such as `models[1].context`. The `providers` action lists each model with the
sizes that count.

**Ollama gives a model a small window of its own accord**, whatever the model can hold: 4k tokens on a graphics card
under 24 GiB, 32k up to 48 GiB and 256k from there (`docs.ollama.com/context-length`, read 2026-12-22). It is set on
Ollama's side, since its `openai` format has no member for it: for every model with `OLLAMA_CONTEXT_LENGTH=64000 ollama
serve` or the slider in the app's settings, for one with `PARAMETER num_ctx` in a `Modelfile`. `ollama ps` shows it as
`CONTEXT`. Write that number here: `context` tells the client, it changes nothing at Ollama.

**Each provider listed receives its key and every prompt sent to it**, so list only a server you trust with both.

**Write a server on this machine as `127.0.0.1`, not `localhost`**: that name leads to `[::1]` first, where another
program can hold the same port and be handed the key and the prompts.

**A server on another machine of your own network may take plain `http`, written as its address**, such as
`http://192.168.1.5:8080/v1`. Which addresses are private the host's `http` decides. A name such as `nas.local` is
`https` only, since it can lead elsewhere. The four addresses where a cloud machine hands out its own credentials
(169.254.169.254, 169.254.170.2, `fd00:ec2::254` and `fd20:ce::254`) are refused by any scheme, listed or not. Plain http
is not encrypted, so **other devices in the network can read the provider's key and every prompt sent to it**: the log
says so once until the setting changes, and `set-key` and `providers` answer it as the provider's `warning`, in the
words of `http`'s `clear_note`, which the host shows beside the setting too.

The setting is an access setting: the host keeps it in the user's access store and refuses a change by the plugin,
because it decides where the plugin may send requests. A provider that breaks a rule is skipped, not the whole list;
the `providers` action and the log say why, the log once until the setting changes. The reason repeats nothing that was
typed but a valid id: an unknown format is not named, and an unknown member is told by its place, since a key may have
been put there by mistake. The host checks each member's kind by the manifest's `shape`, but not `models`, since no
shape can say that an item is a text or a record.

A provider's models are offered as `<id>/<model>`, for example `groq/llama-3.1-70b`. The part before the first slash
picks the provider, and the upstream is asked for the rest.

Three numbers bound a request. One out of its range costs nothing but itself: its default stands in, which the log and
the `providers` action say.

| setting | default | from, to | bounds |
| --- | --- | --- | --- |
| `idle_seconds` | 600 | 1, 86400 | how long a provider may send nothing before the request is given up |
| `request_seconds` | 3600 | 1, 86400 | how long a request may take in all, a stream among them, so a provider sending a byte now and then does not hold one of the 32 answers the host lets a plugin have open |
| `body_limit_bytes` | 33554432 | 1, 1073741824 | how much is read of a whole answer, and of a stream that yields no event |

A silent provider is thrown, and so left for the next provider, only after `idle_seconds`: a model may think for minutes
before its first byte, so a shorter limit is the user's to choose.

## Keys

| action | inputs | does |
| --- | --- | --- |
| `add` | `service`, one of `services.json`, or `provider`, `baseUrl` and `format`; `models`, `efforts` when given, and `key` as a secret, left out for a server that checks none; `agree` when asked | without `models` asks the server which it has and answers with the question which of them to use. The provider stands in the setting `asked` meanwhile, for that run alone, so a run that is killed leaves nothing in the list; with them puts the provider into the `providers` setting and stores its key; the setting is as before when the provider cannot be used or its key is refused |
| `providers` | | lists each provider and the keys no provider has |
| `pause`, `resume` | `provider` | nothing is sent to a paused provider until it is resumed, also over a new key |
| `try-again` | `provider` | forgets every limit and refusal its accounts rest for, as after one was topped up |
| `add-account` | `provider`, `name`, and `key` as a secret | adds an account behind the provider's others, refused for a key another of them has. At a service whose terms speak against several, `add-account` and `add` ask first, for `agree`, once any provider on its address has a key, whatever that is called |
| `first-account` | `provider`, `account` | has that account asked before the others |
| `set-key` | `provider`, `account`, and `key` as a secret | stores the key of an account of a configured provider and forgets its cooldown, with a `warning` when others in the network can read it |
| `remove-account` | `provider`, `account` | deletes the account and its key |
| `remove` | `provider` | takes the provider out of the setting and forgets how it stood; its keys stay |
| `remove-key` | `provider` | deletes every key of a provider, also of one the setting no longer holds |

`account` is an account's number or its name. Left out where there are several, the action changes nothing and answers
`{"ask": {"input": "account", "say": "Which account? Type its number: 1, 2 (work)"}}`. A text that begins
like a known key (`sk-`, `gsk_`, `AIza`), holds a run of 20 letters and digits, or is the key given beside it is refused as a
name or an account and not repeated.

**Actions on one provider wait for each other**, in every process, from their first look at its accounts to their last write, so
the second is told what the first left, and after five seconds that another one is open. No request waits for them. An `add-account` that fails leaves neither account nor key.

`add` and `remove` change the setting by the manifest's `setting`, which the host does on the user's word: the plugin
itself may not write a setting that names what it may reach.

`providers` answers `{provider, items, models, problems}`, the shape an interface reads of any plugin. An item's `state`
is `ready` for a saved key, which says "key saved" since only a request tells whether it works; `limited`, with `until`;
`paused`; `problem`, for a provider that is skipped, whose store is damaged, has no key for its address, or whose key was refused and no request
since then went another way; and `unused` for a key no provider has. `fix` says what to do. A provider that is not
skipped has its `baseUrl`, `format` and `models` too, and a `warning` when others in the network can read what it is
sent, and each of the `models` names it as its `item` and has the `context` the setting gives it. `credential` is `key` where one is
saved, `missing` where there is none, and `none` where the user left it out on adding; a provider that is skipped or whose store
cannot be read has no `credential`. `problems` tells which number a default stands in for.

**A provider whose keys cannot be read hides no other.** It is listed as a `problem` that says why, or `paused` with the reason behind
it, and without `credential` and `accounts`. A key no provider uses that cannot be read is no item but one of the `problems`.

### Several accounts at one provider

A provider has an account for each key it was given, numbered from 1, a number not given again while a later account is left. **A
request goes to the first account in the user's order that is free**, so one that was limited is asked again as soon as its
limit ends, which costs one full reading of the conversation there: a vendor caches a prompt for one account alone. **One whose
limit ends within five seconds is not passed over**: every request is answered with its limit, naming it, and routing waits for
it once, so that other windows and subagents stay on it too. The order is
that in which they were added, changed by `first-account`.

- A failure names the account it happened on (`account`), and `accounts` lists them in that order, each free, or limited and
  until when. routing goes on with the next free one in the same request, before any other connector's; this plugin serves one
  account a call and never tries a second by itself.
- With all of them limited the answer is a 429 with the time the first one ends, and nothing is sent.
- The name is for the list alone. Logs and the names of secrets hold the number, since a name may be the user's address.
- The same key twice is refused, as both entries would share one limit. Two keys of one vendor account cannot be told apart and
  only cost one more request.
- `providers` has each in the item's `accounts`, in the user's order, its number as `id` and with its own `state`, `until`, `fix` and
  `credential`; a provider with one account has no such list. It says in words too how each stands, for which models one is limited or was refused, which is asked next and which was asked last.
  The item is `ready` while one can answer for a listed model.

A key is kept in the host's secrets as `provider.<id>.key.<account>` and never in a setting or a log. **It belongs to the origin
(scheme, host and port) of the provider's `baseUrl` when it was set**, which is stored with it: after a change of origin
it is not sent and the provider answers 401 until `set-key` is run again, while another path of the same origin keeps
it.

**Only `remove-account` and `remove-key` delete a key.** One whose provider left the setting stays, listed by `providers`, since
applications have providers of their own and share the keys, and a damaged settings file reads as one without providers;
until it is removed, its origin keeps it from being sent anywhere else. `accounts/keys.json` notes which accounts of which
providers were given a key, since the host's secrets cannot be listed: a provider whose store was lost has all of them back,
without their names and their order. **A damaged store serves nothing and says so in the list.** The next action on its
provider, such as `try-again`, sets it aside as `provider.<id>.json.damaged` and starts a new one in the same way. One that is there and cannot be read, as while
another program holds it, is told as such and never replaced. An id a provider spells in another case is not listed: on
Windows the two name one secret.

**The key is never part of the command.** `key` is a secret input, so `--input key=...` is refused:

```
spisor-host action <loader> custom-connector set-key --input provider=groq
printf %s "$KEY" | spisor-host action <loader> custom-connector set-key --input provider=groq
```

In a terminal the first asks `API key (not shown as you type):`; in a script the second hands it over on standard input,
where a file (`< key.txt`) serves as well; fill `KEY` with `read -rs KEY` or from a password manager. A key once given
as `key=...` still stands in the shell's history, and any program of the same user could read it while the command ran:
make a new one at the vendor, set that, and revoke the old one.

A server that checks no key still needs one set, any text.

**What a provider repeats of its key in a failure** is overwritten with `*`: in the failure's headers and body, and in
a stream's error event, whose members beside type and message are left out when the key is in one of the event's texts.
It is found as it is or with characters written as JSON escapes (`\/`, `\"`, `\u0061`), at any depth of JSON inside
JSON, and at the end of a text that was cut, its first part from 4 characters on. A key under 8 characters is found only
where no letter or digit stands beside it, since it may be a word like `ollama`.

**A good answer is never changed**, whole or streamed: what the model wrote may be the user's own file, and the key of a
local server is often a word such as `not-needed`. So a model that repeats the key repeats it to the client.

Not hidden: a key a provider writes in another form (percent-encoded, base64, masked in the middle), or cuts anywhere
but at a text's end.

## What a request is sent as

| `format` | url | key header | further headers |
| --- | --- | --- | --- |
| `openai` | `<baseUrl>/chat/completions` | `Authorization: Bearer <key>` | |
| `openai-responses` | `<baseUrl>/responses` | `Authorization: Bearer <key>` | |
| `gemini` | `<baseUrl>/models/<model>:generateContent`, streamed `:streamGenerateContent?alt=sse` | `x-goog-api-key: <key>` | |
| `anthropic` | `<baseUrl>/messages` | `x-api-key: <key>` | `anthropic-version: 2023-06-01`, and the client's own `anthropic-beta` |

**The Anthropic version stays at 2023-06-01 on purpose.** `2026-10-21` is a newer version of the API, not a date on
which it changed: it refuses `temperature`, `top_p` and `top_k` on every model, which clients of the other formats send.
Under 2023-06-01 they are taken by the models up to Claude 4.6 without thinking; Claude 4.7 and later take only a
`temperature` of 1 and a `top_p` of 0.99 and no `top_k`, and every model refuses `temperature` and `top_p` together.
Such a request goes out as the client sent it and the API's 400 comes back.

Every `anthropic-beta` header of the client goes on, joined into one, which the connector's models answer asks a proxy for
while a provider of that format is there; no other header of the client does but
those the provider's `headers` take. The provider's id is the request's route key, so a route plugin such as `proxy-pool`
can keep one proxy per provider.

The bodies are forebay-library's `openai`, `responses`, `gemini` and `anthropic` services', whose `CONTENT.md` says what each writes.
An `openai` provider is asked with `max_completion_tokens` and `stream_options`, as OpenAI's current models need:
OpenAI, Groq, Ollama, llama.cpp and vLLM read both. A server that documents only the older members may refuse them (the
request in Mistral's `docs.mistral.ai/openapi.yaml` has neither and allows no further member), or ignore the maximum
(DeepSeek and LM Studio document `max_tokens`): with `"dialect": "older"` the maximum goes out as `max_tokens` and no
usage is asked for, so a stream reports its tokens only if the server does so unasked.

**What a format has no place for is left out, and the log names it once a model**, such as `top_k` for OpenAI.

**An `openai-responses` provider's thinking is kept across turns and stored by nobody else.** The provider is asked to
store nothing, so it hands its thinking out encrypted, and it comes back in the conversation the application sends. It
goes back only to the provider, address, account and model that wrote it, since no other can read it; to any other the
conversation goes without. When the provider refuses it all the same, as after its key was exchanged for another
organization's under the same account number, the request is sent once more without the refused thinking and the log says
so. It stays out of that conversation from then on, while what the model thinks after it is given back; a restart of the
host forgets that. The provider may then refuse it once more, and all thinking of the conversation up to then stays out,
the newer too, since the refusal does not say for sure which was meant. The conversation holds the provider's id and address, the
account's number and the model's name beside the thinking, never the key.

## What it answers

| case | answer |
| --- | --- |
| no slash in the model, a request the format cannot hold | FAILURE 400, `FOREBAY_REPLY_INVALID_REQUEST` |
| an unknown or skipped provider, as one removed while the models it was listed with are still asked for | FAILURE 410, `FOREBAY_REPLY_API_ERROR`, at which routing asks for the models anew |
| no key, or one no header can carry | FAILURE 401, `FOREBAY_REPLY_API_ERROR`, naming the `set-key` action |
| every account of the provider cools, one of them after a rate limit | FAILURE 429, `FOREBAY_REPLY_RATE_LIMITED`, with the wait until it frees, nothing sent |
| every account cools, and none for a limit | FAILURE 402 when the first to free has no credit, else 401, `FOREBAY_REPLY_API_ERROR`, with that wait, nothing sent |
| the provider is paused | FAILURE 503, `FOREBAY_REPLY_PROVIDER_FAILURE` |
| the provider answers anything but 2xx | FAILURE with its status, its body up to the limit, the headers in `src/failure.c` and `src/named_wait.c`, and the wait those or its body name |
| a 2xx whose body holds an `error` that says something, or an empty one and no answer | the same, with the status the error stands for: its `code` when that is one, as a number or as text, else what the vendors document for its `type` or `code`, else 502 |
| a 2xx whose body is not the format's answer (a choice with a `message`, `output`, `content`, or for Gemini `candidates` or `promptFeedback`), is over the limit, or is empty | FAILURE 502, `FOREBAY_REPLY_PROVIDER_FAILURE` |
| a setting, the secrets or the accounts cannot be read, the host's `http` refuses, the connection breaks, a cancel | THROWN, saying why |
| otherwise | STREAM when the request asks for one, else RESPONSE |

**An answer to a request for a stream is known by its first character**, not by its content type, since some servers
send events as `application/json`: `{`, `[`, `<` or nothing at all is a whole body, anything else a stream. A byte order
mark, blanks and an event stream's comment lines before it are passed over, before a stream as before a body. So `handle`
answers once that character came, and a page or an error in place of the stream is still a FAILURE with a status. A
whole answer, as a server sends that ignores `stream`, is handed on as the events a stream of it would have been: both
proxies write a RESPONSE as plain JSON, which a client waiting for a stream cannot read. The events keep the stop
sequence and what a tool call carries beside its input, such as Gemini's `thoughtSignature`, and leave out what the format
keeps beside the message, such as `system_fingerprint`.

A stream that is cut ends in an error event of its format's decoder, never as a complete answer. The connector's own
failures are JSON, `{"reply_kind": "<a forebay_reply_kind by its name in reply.h>", "message": "..."}`.

### How long a key cools

A 429 cools the account **for the model that was asked**, since vendors count by model, free plans above all, until the time it names, or for 7.5 seconds when it names none. Anthropic's spend cap (`enforced_spend_limit_reached`) is the account's own and cools it
for all of them; where another vendor counts across models, each model is asked once and then rests too. A 401 cools it for under a second, or for
45 where the provider has other accounts, so that not every request goes there first; an account without credit for ten
minutes or until `try-again`. **A 429 is no limit but missing credit when its error says so** (`insufficient_quota`, OpenAI's,
and `billing_error`) and the answer has no `retry-after`, and is handed on as a 402. **A 400 or a 403 says nothing of the key unless its error names it** by its `code`, its `type` or a detail's
`reason` (`invalid_api_key`, `authentication_error`, `API_KEY_INVALID`): a 403 is as often a model, a region or a text the
account may not have. Such an account cools for nothing, but for ten minutes it is asked last for that model, as every request
would else be sent to it first and then again to the next. Google answers a key that is no good with a 400 and that reason
([error_reason.proto](https://github.com/googleapis/googleapis/blob/master/google/api/error_reason.proto)). A refusal told in a
sentence alone, as Google's of a key that leaked, is not read. A refused key is handed on as a 401, the contract's status for it,
with the vendor's own body; the provider's item says which status it was. The client is told the whole wait, at most 31 days, but **the key cools for a day at most**: a limit may be
raised long before the time it names, so the provider is asked once a day, and a request before that is told the wait
until then. Read, whatever the provider's format, the first of these that lies ahead:

1. `retry-after` in seconds or as an HTTP date, `anthropic-ratelimit-unified-reset` and `-5h-reset`, and
   `retry-after-ms`;
2. Anthropic's monthly spend cap, `error_code` `enforced_spend_limit_reached`, which its documentation ends at 00:00 UTC
   on the first day of the next month;
3. the latest reset among OpenAI's `x-ratelimit-reset-*` and Anthropic's `anthropic-ratelimit-*-reset` whose limit has
   nothing left or does not say what is, or the soonest of all of them when each still has some;
4. OpenRouter's `x-ratelimit-reset`, a time in milliseconds;
5. Google's `RetryInfo` in the body.

`set-key` and `try-again` forget the cooldown, so they also end one early. A wait told only in a sentence is not read, such as the 400
at a spend limit an organization set itself.

A cooldown survives a restart. When the clock goes back, what was left of it when the key was last asked for is left
again, so it neither ends nor grows by the change; the time between that last request and the change is waited twice,
since nothing recorded it. A request that was sent with a key replaced since cools nothing: the key's account in the store
keeps when the key was set, and a request reports only on the key it claimed. A success does not end a
cooldown: it can only have been asked for before the limit. Routing moves to the user's next model on a refused
key, a paused or removed provider and a limit alike; with none behind it the request ends with this connector's
answer, or for a refused key with routing's own.

A claim, a report and a new key are one step each to every thread and process, by a lock per provider. It is never held
over the host's secrets, which may ask the user, so nobody waits for an answer another request is asked for.

### Cancelling

A cancel, from any thread, ends the call its token names: a request that waits, for the provider's lock too, an answer being read, and a stream
handed back until its release, also one that gets nothing but pings. A `next` that waits then answers at once that the
request was cancelled. A cancel for a token no call has, or no longer has, does nothing.

What waits inside the host's secrets is not ended, since they take no cancel: the call ends once they answer.

Deactivating the plugin cancels every call and stream, ends an action that waits for a provider's lock, answers later calls at once as stopped, and returns once the
calls inside it have. What it had handed back stays valid until its holder releases it.

## Limits

- A key is known as the same one only within its provider.
- The formats are the three of forebay-library.
- A base url with spaces around it is not taken.

## Structure

- `src/plugin.c`, `src/plugin_config.c`, `src/plugin_keys.c`: the entry on weivel/c's layer, the settings through
  `weivel.config`, the log through `weivel.log` (the application's `logs` folder, one file a day and start), and the
  methods `custom-connector:keys` behind the actions.
- `src/connector.c`: the contract's operations. `src/serve.c` brings a request to its provider, `src/upstream_answer.c`
  brings the answer back, and `src/serving.c` holds what both answer with. `src/reply_stream.c` is a stream being read,
  `src/response_events.c` a whole answer told as one.
- `src/provider_list.c`, `src/provider_rules.c`, `src/catalog.c`: the `providers` setting, what makes one usable, which
  one serves a model, and the models offered.
- `src/service_list.c`, `src/model_question.c`, `src/listed_models.c`, `src/model_choices.c`, `src/account_terms.c`: what
  `services.json` holds, the question which models to use, and what is asked before one more account.
- `src/provider_keys.c`, `src/provider_origin.c`, `src/account_notes.c`, `src/noted_keys.c`: an account's key in the secrets,
  the origin it is for, which accounts have one, and which keys no provider names.
- `src/provider_accounts.c`, `src/account_record.c`, `src/account_store.c`, `src/patient_lock.c`: a provider's accounts with
  their cooldowns, names and order in `<plugin folder>/accounts/provider.<id>.json` through forebay-library's `accounts`, and
  the lock a cancel ends the wait for. `src/provider_pause.c`: the paused providers, in `paused.json` beside them.
- `src/model_rests.c`, `src/account_words.c`: for which models an account rests, and what a list says of it.
- `src/keyed_accounts.c`, `src/account_items.c`, `src/listed_accounts.c`, `src/account_actions.c`, `src/several_accounts.c`: which accounts have a key,
  the contract's `accounts`, what the user does to an account, and what a provider's item says of several.
- `src/output_limit.c`, `src/said_once.c`: the maximum and the thinking budget a request goes out with, Anthropic's
  least one among them, and which models the log named for it.
- `src/wire_format.c`, `src/upstream_request.c`, `src/older_dialect.c`, `src/answer_shape.c`, `src/failure.c`,
  `src/named_wait.c`, `src/vendor_time.c`: the only files that know a vendor: its service, its urls and headers, what
  its answer holds, and how it names a wait.
- `src/secret_text.c`: finds and hides the key in a failure a provider sends back.
- `src/upstream_call.c`, `src/token_table.c`: one request through the host's `http`, and the running calls by token,
  which deactivation cancels and waits for.

## How it is tested

`forebay-library` with its nested `library`, and weivel's `core`, `standard`, `libffi` and `c`, `naula` and `download`,
are checked out under `siblings/` at the commits `repo.json` pins. The plugin builds as `custom-connector.plugin` on
every platform, the name `plugin.json`'s `entry` gives.

- `accounts_test` calls the contract and the actions over a provider with three accounts: which one is asked, what a failure
  leaves for the next request, two requests at once, and what the item says.
- `vectors_test` runs every vector under `test/vectors/providers`: the provider rules, the model lookup, the catalog,
  each format's url and headers, and what a status and its headers say of a key.
- `connector_test`, `answer_test`, `cooldown_test`, `secret_test`, `stream_test` and `keys_test` call the contract and
  the actions over a fake `http` and fake secrets, with forebay-library's real accounts and wire formats; cancellation
  runs from a second thread.
- `plugin_test` activates and deactivates the real entry over a context of its own, with calls and streams still held.
- `out_of_memory_test` fails every allocation of every operation, one at a time and from that one on.
- `proof_test` runs through the real host on `spisor/library`'s host proof kit, with a test-only C plugin consuming
  `forebay.connector` and a loopback server standing in for every vendor.

## License

[![MIT License](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)
