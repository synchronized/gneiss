// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Gneiss contributors

#include <array>
#include <caors/async/completion.h>
#include <emscripten.h>
#include <gneiss/infrastructure/io/http.h>

// 仅在浏览器主线程使用。先复制参数，再异步读取。响应头、Wasm 临时区和累计正文分别限长。
// clang-format off
EM_JS(void, cancel_read, (void* id), {
  const active = Module['gneissFetch'];
  if (active && active.has(id)) active.get(id).abort();
});
EM_JS(void, begin_read, (void* id, const char* address, const char* version,
                         const char* range, unsigned limit, char* header, char* scratch), {
  const url = UTF8ToString(address);
  const tag = UTF8ToString(version);
  const requested = UTF8ToString(range);
  const active = Module['gneissFetch'] || (Module['gneissFetch'] = new Map());
  const control = new AbortController();
  active.set(id, control);
  (async () => {
    let status = 0;
    try {
      const response = await fetch(url, {
        headers: {Range: requested, 'If-Match': tag},
        redirect: 'error', credentials: 'same-origin', signal: control.signal
      });
      if (response.status !== 206) { status = response.status; return; }
      if (response.headers.get('ETag') !== tag) { status = 412; return; }
      const contentRange = response.headers.get('Content-Range') || "";
      const encoding = response.headers.get('Content-Encoding');
      if ((encoding && encoding !== 'identity') || contentRange.length >= 96 ||
          !/^bytes [0-9]+-[0-9]+[/][0-9]+$/.test(contentRange)) return;
      for (let i = 0; i < contentRange.length; i++) HEAPU8[header+i] = contentRange.charCodeAt(i);
      HEAPU8[header+contentRange.length] = 0;
      const reader = response.body.getReader();
      let used = 0;
      for (;;) {
        const chunk = await reader.read();
        if (chunk.done) break;
        if (control.signal.aborted) return;
        if (chunk.value.length > limit-used) { status = -1; return; }
        used += chunk.value.length;
        for (let pos = 0; pos < chunk.value.length; pos += 16384) {
          const part = chunk.value.subarray(pos, pos+16384);
          HEAPU8.set(part, scratch);
          _gneiss_fetch_append(id, part.length);
        }
      }
      status = 206;
    } catch (_) {
      status = 0;
    } finally {
      active.delete(id);
      control.abort();
      _gneiss_fetch_finish(id, status);
    }
  })();
});
// clang-format on

namespace gneiss::io {
namespace {
using response = result<http_response>;
struct transfer {
  struct abort {
    transfer* self;
    void operator()() const noexcept { cancel_read(self); }
  };
  std::shared_ptr<io::limits> state;
  std::string tag;
  caors::byte_buffer buffer;
  caors::completion_source<response> done;
  std::array<char, 96> header{};
  std::array<char, 16384> scratch{};
  std::stop_token token;
  std::stop_callback<abort> cancellation;
  transfer(std::shared_ptr<io::limits> owner, std::string etag,
           caors::completion_source<response>&& source, std::stop_token stop)
      : state(std::move(owner)), tag(std::move(etag)), buffer(state->budget),
        done(std::move(source)), token(stop), cancellation(token, abort{this}) {}
};
class browser final : public http_transport {
public:
  explicit browser(std::shared_ptr<io::limits> owner) : state_(std::move(owner)) {}
  caors::task<response> fetch(std::string url, std::string tag, std::uint64_t offset,
                              std::size_t count) const override {
    auto token = co_await caors::this_coro::cancellation_token{};
    if (state_->closed || token.stop_requested())
      co_return caors::unexpected{error::closed};
    if (!count || offset > UINT64_MAX - (count - 1))
      co_return caors::unexpected{error::range};
    auto& host = co_await caors::this_coro::runtime{};
    auto pair = caors::make_completion<response>(host);
    if (!pair)
      co_return caors::unexpected{error::closed};
    auto op = std::make_unique<transfer>(state_, std::move(tag), std::move(pair->first), token);
    if (!op->buffer.try_reserve(count))
      co_return caors::unexpected{error::budget};
    auto range = "bytes=" + std::to_string(offset) + "-" + std::to_string(offset + (count - 1));
    auto* pending = op.release();
    begin_read(pending, url.c_str(), pending->tag.c_str(), range.c_str(), count,
               pending->header.data(), pending->scratch.data());
    auto result = co_await pair->second.observe();
    if (!result)
      co_return caors::unexpected{token.stop_requested() ? error::cancelled : error::failed};
    co_return **result;
  }

private:
  std::shared_ptr<io::limits> state_;
};
}

extern "C" EMSCRIPTEN_KEEPALIVE void gneiss_fetch_append(void* id, unsigned size) {
  auto& op = *static_cast<transfer*>(id);
  if (!op.token.stop_requested() && !op.state->closed)
    op.buffer.append(std::as_bytes(std::span{op.scratch.data(), size}));
}
extern "C" EMSCRIPTEN_KEEPALIVE void gneiss_fetch_finish(void* id, int status) {
  std::unique_ptr<transfer> op{static_cast<transfer*>(id)};
  if (op->token.stop_requested() || op->state->closed) {
    (void)op->done.try_set_value(response{caors::unexpected{error::closed}});
    return;
  }
  if (status <= 0) {
    (void)op->done.try_set_value(
        response{caors::unexpected{status < 0 ? error::limit : error::failed}});
    return;
  }
  auto frozen = std::move(op->buffer).freeze();
  if (!frozen) {
    (void)op->done.try_set_value(response{caors::unexpected{error::budget}});
    return;
  }
  (void)op->done.try_set_value(
      response{http_response{status, op->header.data(), std::move(op->tag), std::move(*frozen)}});
}

std::shared_ptr<const http_transport> browser_fetch(io::runtime& runtime) {
  return std::make_shared<browser>(runtime.state());
}
} // namespace gneiss::io
