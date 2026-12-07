# make test : unit tests on the host (Mac or Linux), no QNX needed
# make lib  : src/decide.c as a shared library for the threshold sweep (tools/sweep/sweep.py)
# make qnx  : QNX 8.0 x86_64 binaries into out/, built in the qnx-build Docker container
CFLAGS = -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2
CORE = src/decide.c src/gate.c
QNX_BINS = attn_resmgr gatekeeper bridge player

test: out/test_gate
	./out/test_gate

out/test_gate: tests/test_gate.c $(CORE) src/*.h
	@mkdir -p out
	$(CC) $(CFLAGS) -o $@ tests/test_gate.c $(CORE)

lib: out/libdecide.so

out/libdecide.so: $(CORE) src/*.h
	@mkdir -p out
	$(CC) $(CFLAGS) -shared -fPIC -o $@ src/decide.c

qnx:
	docker exec -w "/home/$$(id -un)$${PWD#"$$HOME"}" qnx-build bash -lc 'source ~/qnx800/qnxsdp-env.sh >/dev/null && \
	  mkdir -p out/qnx && Q="qcc -Vgcc_ntox86_64 $(CFLAGS)" && \
	  $$Q -o out/qnx/attn_resmgr src/attn_resmgr.c && \
	  $$Q -o out/qnx/gatekeeper src/gatekeeper.c $(CORE) && \
	  $$Q -o out/qnx/bridge src/bridge.c $(CORE) -lsocket && \
	  $$Q -o out/qnx/player src/player.c'

.PHONY: test lib qnx
