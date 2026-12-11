// eatlead - one hook on the game's show / hide dialog ops, with listeners. See eatlead_dialog_ops.h.

#include "eatlead_dialog_ops.h"

#include "generated/default/eatlead_funcs.h"

#include <array>
#include <atomic>
#include <cstring>

#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>

namespace eatlead::dialog_ops {

namespace {

constexpr size_t kMaxListeners = 8;
std::array<Listener, kMaxListeners> g_listeners{};
std::atomic<size_t> g_listener_count{0};

// True when a listener consumed the op.
bool Notify(Kind kind, PPCContext& ctx, u8* base) {
  const size_t count = g_listener_count.load(std::memory_order_acquire);
  const u32 op = ctx.r3.u32;
  bool consumed = false;
  for (size_t i = 0; i < count; ++i) {
    consumed = g_listeners[i](kind, op, ctx, base) || consumed;
  }
  return consumed;
}

}  // namespace

void AddListener(Listener listener) {
  const size_t count = g_listener_count.load();
  for (size_t i = 0; i < count; ++i) {
    if (g_listeners[i] == listener) {
      return;
    }
  }
  if (count == kMaxListeners) {
    return;
  }
  g_listeners[count] = listener;
  g_listener_count.store(count + 1, std::memory_order_release);
}

std::string PrintOp(PPCContext& ctx, uint8_t* base, uint32_t op) {
  auto load32 = [base](u32 addr) {
    return __builtin_bswap32(*reinterpret_cast<const u32*>(base + addr));
  };
  const u32 printer = load32(load32(op) + 0x60);
  PPCFunc* fn = rex::ppc::ResolveFunction(printer);
  if (!fn) {
    return {};
  }
  const PPCContext saved = ctx;
  const u32 sp = ctx.r1.u32;
  const u32 buffer = (sp - 0x500) & ~0xFu;
  constexpr u32 kBufferSize = 0x300;
  std::memset(base + buffer, 0, kBufferSize);
  ctx.r1.u32 = sp - 0xA00;
  ctx.r3.u32 = op;
  ctx.r4.u32 = buffer;
  fn(ctx, base);
  const char* text = reinterpret_cast<const char*>(base + buffer);
  std::string out(text, strnlen(text, kBufferSize - 1));
  ctx = saved;
  return out;
}

}  // namespace eatlead::dialog_ops

using namespace eatlead::dialog_ops;

// gcDoUIShowDialog::Execute(op).
REX_HOOK_RAW(sub_82259630) {
  if (Notify(Kind::kShow, ctx, base)) {
    REXLOG_INFO("eatlead_dialog_ops: show op {:08X} consumed by a listener", ctx.r3.u32);
    return;
  }
  __imp__sub_82259630(ctx, base);
}

// gcDoUIHideDialog::Execute(op).
REX_HOOK_RAW(sub_82259258) {
  if (Notify(Kind::kHide, ctx, base)) {
    REXLOG_INFO("eatlead_dialog_ops: hide op {:08X} consumed by a listener", ctx.r3.u32);
    return;
  }
  __imp__sub_82259258(ctx, base);
}
