// IcheIPTV - IPTV player for Windows and Linux
// Copyright (C) 2026 Artic Fox Apps
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Offline translator, a separate program so that the engine (Marian/Bergamot, MPL-2.0) can neither crash nor bloat
// the player. It is started in the directory of the language model (model.bin, lex.bin, vocab.spm), reads one
// sentence in UTF-8 per line and answers each with one line. An empty line at the start means "ready".
#include "translator/parser.h"
#include "translator/response.h"
#include "translator/response_options.h"
#include "translator/service.h"

#include <algorithm>
#include <iostream>
#include <string>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

int main()
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    using namespace marian::bergamot;
    // Relative names: the path itself may contain letters that the engine cannot open on Windows.
    const auto options = parseOptionsFromString(R"(
models: [model.bin]
vocabs: [vocab.spm, vocab.spm]
shortlist: [lex.bin, false]
beam-size: 1
normalize: 1.0
word-penalty: 0
max-length-break: 128
mini-batch-words: 1024
workspace: 64
max-length-factor: 2.0
skip-cost: true
cpu-threads: 0
quiet: true
quiet-translation: true
gemm-precision: int8shiftAlphaAll
alignment: soft
)");
    BlockingService service{BlockingService::Config{}};
    const auto model = std::make_shared<TranslationModel>(options);
    std::cout << '\n' << std::flush;

    std::string line;
    while (std::getline(std::cin, line)) {
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        std::string text;
        if (!line.empty())
            text = service.translateMultiple(model, {std::move(line)}, {ResponseOptions{}}).front().target.text;
        std::replace(text.begin(), text.end(), '\n', ' ');
        std::cout << text << '\n' << std::flush;
        line.clear();
    }
    return 0;
}
