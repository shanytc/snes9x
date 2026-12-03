/*****************************************************************************\
     Snes9x - Portable Super Nintendo Entertainment System (TM) emulator.
                This file is licensed under the Snes9x License.
   For further information, consult the LICENSE file in the root directory.
\*****************************************************************************/

#ifndef _SGB_GB_CRC32_H_
#define _SGB_GB_CRC32_H_

#include <array>
#include <cstddef>
#include <cstdint>

namespace SGB {

// Standard CRC-32 (zlib/PNG polynomial); the table is built at compile time.
inline uint32_t Crc32(const uint8_t *d, size_t n)
{
	static constexpr std::array<uint32_t, 256> table = [] {
		std::array<uint32_t, 256> t{};
		for (uint32_t i = 0; i < 256; ++i)
		{
			uint32_t c = i;
			for (int k = 0; k < 8; ++k)
				c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : (c >> 1);
			t[i] = c;
		}
		return t;
	}();
	uint32_t crc = 0xFFFFFFFFu;
	for (size_t i = 0; i < n; ++i)
		crc = table[(crc ^ d[i]) & 0xFF] ^ (crc >> 8);
	return crc ^ 0xFFFFFFFFu;
}

} // namespace SGB

#endif
