#include "word_document.h"

#include "documents.h"
#include "file_doc.h"
#include "str.h"

namespace dornix {

bool WordDocument::can_write(const std::string& ext) {
    return ext == ".docx" || ext == ".odt" || ext == ".rtf";
}

Bytes WordDocument::encode(TextView markdown, const std::string& ext, const std::string& title) {
    const markup::Blocks blocks = markup::parse(narrow(markdown));
    return ext == ".odt"   ? documents::to_odt(blocks, title)
           : ext == ".rtf" ? documents::to_rtf(blocks, title)
                           : documents::to_docx(blocks, title);
}

Text WordDocument::read(ByteView data) {
    if (data.empty()) {
        return {};
    }
    markup::Document found = documents::read(data, ext_);
    title_ = std::move(found.title);
    lost = std::move(found.lost);
    agreed = false;
    return wide(markup::show(found.blocks));
}

Bytes WordDocument::write(const Text& text) const {
    return encode(text, ext_, title_);
}

}  // namespace dornix
