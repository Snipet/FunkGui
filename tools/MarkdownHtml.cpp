// FunkGuiMarkdownHtml: Markdown on the standard input, HTML on the standard output, for checking the parser
// (text/Markdown.h) against the specifications' examples and other parsers (tools/markdown/check_spec.py). It writes
// raw HTML as it stands: a development tool, not a converter for untrusted text.
//
//   FunkGuiMarkdownHtml < in.md
//   FunkGuiMarkdownHtml --batch     many documents, each ended by the byte 0x1E, answered in order, each ended by 0x1E

#include "../test/unit/markdown_html.h"

#include <cstdio>
#include <cstring>
#include <string>

int main(int argc, char** argv)
{
    const bool batch = argc > 1 && std::strcmp(argv[1], "--batch") == 0;
    std::string doc;
    const auto answer = [&]
    {
        const std::string h = mdhtml::html(doc);
        std::fwrite(h.data(), 1, h.size(), stdout);
        doc.clear();
    };
    for (int c = std::getchar(); c != EOF; c = std::getchar())
        if (batch && c == 0x1E)
        {
            answer();
            std::putchar(0x1E);
        }
        else
            doc.push_back(static_cast<char>(c));
    if (!batch)
        answer();
    return 0;
}
