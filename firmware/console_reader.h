// firmware/console_reader.h - assembles serial console bytes into command
// lines (refactor-kernel-structure D3). No Circle includes, so the host
// tests use exactly this code.
//
// Rules (unchanged from the former CKernel::PollConsole):
//   - CR or LF ends a line; an empty line is ignored (so CRLF gives one line)
//   - only printable ASCII (32..126) is kept, everything else is dropped
//   - a line keeps at most MAX_LEN characters; further ones are dropped
//     until the end of the line
#ifndef SE_CONSOLE_READER_H
#define SE_CONSOLE_READER_H

#include <stddef.h>

namespace se {

class ConsoleReader {
public:
    static constexpr size_t MAX_LEN = 31;

    // Feeds one byte. Returns the finished line when this byte ends a
    // non-empty line, otherwise nullptr. The returned text stays valid until
    // the next call.
    const char *Feed(char ch) {
        unsigned char c = (unsigned char)ch;
        if (c == '\r' || c == '\n') {
            m_line[m_len] = '\0';
            bool any = m_len > 0;
            m_len = 0;
            return any ? m_line : nullptr;
        }
        if (m_len < MAX_LEN && c >= ' ' && c < 127) m_line[m_len++] = (char)c;
        return nullptr;
    }

private:
    char   m_line[MAX_LEN + 1] = {};
    size_t m_len = 0;
};

} // namespace se

#endif
