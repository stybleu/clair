// V0.79.1: the module pdf (import pdf), written in Clair and built into the compiler.
// Its C part (clair_pdf_rt.c) reads the file: nothing to install (no poppler, no zlib).
// The text keeps its lines and its columns, like pdftotext -layout: the columns of a table
// stay apart by two spaces at least.

// the text of each page ([] when the file cannot be read: pdf.error() says why)
def pages(path: string) -> list[string] {
    return __pdf_pages(path)
}

// all the text, page after page ("" when the file cannot be read)
def text(path: string) -> string {
    return "\n".join(__pdf_pages(path))
}

// the lines of all the pages, one after the other ([] when the file cannot be read)
def lines(path: string) -> list[string] {
    let out: list[string] = []
    for p in __pdf_pages(path) {
        for l in p.split("\n") {
            out.append(l)
        }
    }
    return out
}

// why the last pdf.pages, pdf.text or pdf.lines gave nothing ("" when it went well)
def error() -> string {
    return __pdf_error()
}
