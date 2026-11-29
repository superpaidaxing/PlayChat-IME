#pragma once

#include <string>
#include <string_view>

namespace PlayChat
{
// An empty result sends the entire, unmodified source to the local model.
std::wstring TranslateTacticalSentence(std::wstring_view source);
} // namespace PlayChat
