// XDK 5849, default.xbe 77d0d1fff682f719b36d6557b49f8b5f589062e9.
#if defined(__linux__) || defined(XBE_VK_TARGET)
#include "xdk/hle.h"

// XACT calls the buffer entries directly and the stream entries through
// unconditional jumps at 0x2ACBDF and 0x2ACBDA. All four SDK handlers take
// the public handle and one argument (stdcall, ret 8). Stale private TOML
// would silently route them back to the original guest implementations.
#if !HAS(IDirectSoundBuffer_Use3DVoiceData) || !HAS(IDirectSoundBuffer_Set3DVoiceData) || \
    !HAS(CDirectSoundStream_Use3DVoiceData) || !HAS(CDirectSoundStream_Set3DVoiceData)
#error "Refresh config/game.toml with xbe_symbols --update"
#endif
#endif
