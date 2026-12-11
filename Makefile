# make test : unit tests on the host (Mac or Linux), no QNX needed
# make lib  : src/decide.c as a shared library for the threshold sweep (tools/sweep/sweep.py)
# make qnx  : QNX 8.0 x86_64 binaries into out/, built in the qnx-build Docker container
# make hero : the hero frame renderer for the Mac (writes a PPM; the QNX build shows it on Screen)
# make judge: about a minute, no QNX needed: unit tests, the QNX chain checks as recorded, the independent
#             Checker over every recorded QNX run in evidence/, and proof that the Checker catches forged logs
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
	  $$Q -o out/qnx/player src/player.c && \
	  $$Q -D_QNX_SOURCE -o out/qnx/intruder tests/qnx/intruder.c && \
	  $$Q -O2 -w -c -o out/qnx/stb_impl.o src/hero/stb_impl.c && \
	  $$Q -DHERO_SCREEN -o out/qnx/hero $(HERO) out/qnx/stb_impl.o -lscreen -lm'

HERO = src/hero/hero.c src/hero/canvas.c

hero: out/hero
	@test $$(out/hero evidence/replay-A-go --video 10 --to 1 2>/dev/null | wc -c) -eq $$((10 * 1280 * 800 * 3)) \
	  && echo "hero --video: 10 frames for 1 s at 10 fps, OK"

out/hero: $(HERO) src/hero/*.h src/hero/stb_impl.c
	@mkdir -p out
	$(CC) -O2 -w -c -o out/stb_impl.o src/hero/stb_impl.c
	$(CC) $(CFLAGS) -o $@ $(HERO) out/stb_impl.o -lm

judge: out/test_gate
	@echo "== 1. Unit tests: the gate rule and the Gatekeeper core, built and run on this machine"
	@./out/test_gate
	@echo; echo "== 2. Chain checks on QNX 8.0 (recorded in evidence/chain-wait1/transcript.txt; rerun: tests/qnx/run_gate.sh)"
	@grep -E "^(PASS|FAIL)" evidence/chain-wait1/transcript.txt | sed 's/^/  /'
	@tail -1 evidence/chain-wait1/transcript.txt
	@echo; echo "== 3. Independent Checker: every decision and action re-verified from the resmgr and player logs"
	@for d in evidence/*/; do python3 tools/checker/check.py $$d limits.lock || exit 1; done
	@echo; echo "== 4. The Checker catches forged logs (six forgeries of evidence/replay-D-none)"
	@sh tools/checker/tamper_test.sh evidence/replay-D-none limits.lock

.PHONY: test lib qnx judge hero
