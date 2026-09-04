#pragma once

#include <guiddef.h>

namespace janus::shell {

// Stable public registration identity.  This value is mirrored by
// packaging/JanusPic.Shell.iss; changing it would orphan existing per-user
// registrations.
// {F8C77E1C-832F-45E6-ACE7-7EC0C426E19B}
inline constexpr CLSID kThumbnailProviderClsid = {
    0xf8c77e1c, 0x832f, 0x45e6,
    {0xac, 0xe7, 0x7e, 0xc0, 0xc4, 0x26, 0xe1, 0x9b}};

}  // namespace janus::shell
