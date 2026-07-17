# Sources are listed explicitly (not globbed) so stray files — e.g. the old
# main.cpp resurrected by an open editor tab — can't break the build.
idf_component_register(SRCS "main.c" "version.c" "sht31.c" "dht22.c" "sensor.c")
