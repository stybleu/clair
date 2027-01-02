cmake_minimum_required(VERSION 3.16)
project(clair C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_executable(clair
    src/main.c
    src/diagnostics.c
    src/dce.c
    src/ad.c
    src/ad_reverse.c
    src/lexer.c
    src/ast.c
    src/parser.c
    src/semantic.c
    src/modules.c
    src/tables.c
    src/units.c
    src/codegen_c.c
    src/web.c
    src/testing.c
    src/glsl.c
    src/wasm_module.c
    src/console.c
)
target_compile_options(clair PRIVATE -Wall -Wextra -Wpedantic)

# V0.42 : the bigint/bigfloat runtime is copied into the generated C,
# so `clair` works from any folder (no src/ needed next to the program).
set(CLAIR_BIG_PARTS
    src/clair_bigint.h src/clair_bigint.c src/clair_bigfloat.h src/clair_bigfloat.c
    src/clair_bigmath.h src/clair_bigmath.c src/clair_big_numbers_rt.h src/clair_big_numbers_rt.c
    src/clair_certfloat.h src/clair_certfloat.c src/clair_certfloat_rt.c)
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_big_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_big_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_runtime.cmake
    DEPENDS ${CLAIR_BIG_PARTS} tools/embed_runtime.cmake
    COMMENT "Embedding the big-number runtime")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_big_runtime.h)

# V0.53: the measure runtime (value ± uncertainty), copied into the programs that use measures
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_measure_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_measure.h\;clair_measure_rt.c" -DNAME=clair_measure_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_measure_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_measure.h src/clair_measure_rt.c tools/embed_file.cmake
    COMMENT "Embedding the measure runtime")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_measure_runtime.h)

# V0.88: what replaces the C library in a page (clair --module)
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_module_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_module_rt.h" -DNAME=clair_module_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_module_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_module_rt.h tools/embed_file.cmake
    COMMENT "Embedding the runtime of the page modules")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_module_runtime.h)

add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_workers.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_workers.js" -DNAME=clair_workers_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_workers.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_workers.js tools/embed_file.cmake
    COMMENT "Embedding Web Workers for --module --workers")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_workers.h)

# V0.55: the module web: its Clair part (read by the compiler as the module web),
# and its C part, copied into the programs that import web
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_web_module.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DRAW=1
            "-DIN=clair_web.cl" -DNAME=clair_web_module_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_web_module.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_web.cl tools/embed_file.cmake
    COMMENT "Embedding the module web")
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_web_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_web_rt.c" -DNAME=clair_web_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_web_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_web_prelude.c" -DNAME=clair_web_prelude_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_web_prelude.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    BYPRODUCTS ${CMAKE_CURRENT_BINARY_DIR}/clair_web_prelude.h
    DEPENDS src/clair_web_rt.c src/clair_web_prelude.c tools/embed_file.cmake
    COMMENT "Embedding the web server")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_web_module.h ${CMAKE_CURRENT_BINARY_DIR}/clair_web_runtime.h)

# V0.56: the module os, the same way
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_os_module.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DRAW=1
            "-DIN=clair_os.cl" -DNAME=clair_os_module_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_os_module.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_os.cl tools/embed_file.cmake
    COMMENT "Embedding the module os")
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_os_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_os_rt.c" -DNAME=clair_os_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_os_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_os_rt.c tools/embed_file.cmake
    COMMENT "Embedding the module os (C part)")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_os_module.h ${CMAKE_CURRENT_BINARY_DIR}/clair_os_runtime.h)

# V0.77: the modules json and requests, the same way
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_json_module.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DRAW=1
            "-DIN=clair_json.cl" -DNAME=clair_json_module_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_json_module.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_json.cl tools/embed_file.cmake
    COMMENT "Embedding the module json")
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_json_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_json_rt.c" -DNAME=clair_json_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_json_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_json_rt.c tools/embed_file.cmake
    COMMENT "Embedding the values of json (C part)")
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_requests_module.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DRAW=1
            "-DIN=clair_requests.cl" -DNAME=clair_requests_module_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_requests_module.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_requests.cl tools/embed_file.cmake
    COMMENT "Embedding the module requests")
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_requests_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_requests_rt.c" -DNAME=clair_requests_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_requests_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_requests_rt.c tools/embed_file.cmake
    COMMENT "Embedding the module requests (C part)")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_json_module.h ${CMAKE_CURRENT_BINARY_DIR}/clair_json_runtime.h
                             ${CMAKE_CURRENT_BINARY_DIR}/clair_requests_module.h ${CMAKE_CURRENT_BINARY_DIR}/clair_requests_runtime.h)

# V0.80: try / except / finally and raise (copied into the programs that use them)
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_try_prelude.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_try_prelude.c" -DNAME=clair_try_prelude_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_try_prelude.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_try_prelude.c tools/embed_file.cmake
    COMMENT "Embedding try / except")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_try_prelude.h)

# V0.82: the page of the browser that shows the window of the module gui
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_gui_page.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_gui_page.html" -DNAME=clair_gui_page_text -DRAW=1
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_gui_page.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_gui_page.html tools/embed_file.cmake
    COMMENT "Embedding the page of the gui window")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_gui_page.h)

# V0.81: f-strings and format(), the format mini-language of Python (also read by the compiler)
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_fmt_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_fmt_rt.c" -DNAME=clair_fmt_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_fmt_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_fmt_rt.c tools/embed_file.cmake
    COMMENT "Embedding the f-strings")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_fmt_runtime.h)

# V0.79.1: the module pdf, the same way
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_pdf_module.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DRAW=1
            "-DIN=clair_pdf.cl" -DNAME=clair_pdf_module_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_pdf_module.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_pdf.cl tools/embed_file.cmake
    COMMENT "Embedding the module pdf")
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_pdf_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_pdf_rt.c" -DNAME=clair_pdf_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_pdf_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_pdf_rt.c tools/embed_file.cmake
    COMMENT "Embedding the module pdf (C part)")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_pdf_module.h ${CMAKE_CURRENT_BINARY_DIR}/clair_pdf_runtime.h)

# V0.72: the methods of a text and the texts counted in characters (C part)
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_text_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_text_rt.c" -DNAME=clair_text_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_text_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_text_rt.c tools/embed_file.cmake
    COMMENT "Embedding the text methods (C part)")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_text_runtime.h)

# V0.61: the module plot, the same way
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_plot_module.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DRAW=1
            "-DIN=clair_plot.cl" -DNAME=clair_plot_module_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_plot_module.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_plot.cl tools/embed_file.cmake
    COMMENT "Embedding the module plot")
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_plot_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_plot_rt.c" -DNAME=clair_plot_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_plot_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_plot_rt.c tools/embed_file.cmake
    COMMENT "Embedding the module plot (C part)")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_plot_module.h ${CMAKE_CURRENT_BINARY_DIR}/clair_plot_runtime.h)

# V0.66: the module gui, the same way
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_gui_module.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DRAW=1
            "-DIN=clair_gui.cl" -DNAME=clair_gui_module_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_gui_module.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_gui.cl tools/embed_file.cmake
    COMMENT "Embedding the module gui")
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_gui_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_gui_rt.c" -DNAME=clair_gui_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_gui_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_gui_rt.c tools/embed_file.cmake
    COMMENT "Embedding the module gui (C part)")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_gui_module.h ${CMAKE_CURRENT_BINARY_DIR}/clair_gui_runtime.h)

# V0.66: the module nbody, the same way
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_nbody_module.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR} -DRAW=1
            "-DIN=clair_nbody.cl" -DNAME=clair_nbody_module_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_nbody_module.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_nbody.cl tools/embed_file.cmake
    COMMENT "Embedding the module nbody")
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/clair_nbody_runtime.h
    COMMAND ${CMAKE_COMMAND} -DSRC=${CMAKE_CURRENT_SOURCE_DIR}
            "-DIN=clair_nbody_rt.c" -DNAME=clair_nbody_runtime_text
            -DOUT=${CMAKE_CURRENT_BINARY_DIR}/clair_nbody_runtime.h
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tools/embed_file.cmake
    DEPENDS src/clair_nbody_rt.c tools/embed_file.cmake
    COMMENT "Embedding the module nbody (C part)")
target_sources(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/clair_nbody_module.h ${CMAKE_CURRENT_BINARY_DIR}/clair_nbody_runtime.h)
target_include_directories(clair PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
