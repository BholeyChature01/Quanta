# QUANTA patch for IXWebSocket: set TCP_NODELAY on sockets the server accepts (the client side
# already does). Without it, small COMMAND messages from the engine can wait for a delayed ACK
# (up to 200 ms on Windows), which breaks the robot's latency budget. Idempotent.
set(f "${SRC}/ixwebsocket/IXSocketServer.cpp")
file(READ "${f}" text)
string(FIND "${text}" "QUANTA_NODELAY" done)
if(done EQUAL -1)
  set(anchor "            // Retrieve connection info, the ip address of the remote peer/client)")
  string(FIND "${text}" "${anchor}" at)
  if(at EQUAL -1)
    message(FATAL_ERROR "patch_ixwebsocket: anchor not found in ${f}; check the pinned version")
  endif()
  string(REPLACE "${anchor}"
    "            {  // QUANTA_NODELAY\n                int quantaNoDelay = 1;\n                setsockopt(clientFd, IPPROTO_TCP, TCP_NODELAY, (char*) &quantaNoDelay, sizeof(quantaNoDelay));\n            }\n\n${anchor}"
    text "${text}")
  file(WRITE "${f}" "${text}")
endif()
