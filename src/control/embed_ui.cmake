file(READ "${HTML}" OPENDRIP_CONTROL_HTML)
file(READ "${ADAPTER}" control_adapter)
string(REPLACE "<script src=\"official-adapter.js\"></script>" "<script>\n${control_adapter}\n</script>"
    OPENDRIP_CONTROL_HTML "${OPENDRIP_CONTROL_HTML}")
configure_file("${TEMPLATE}" "${OUTPUT}" @ONLY)
