# tessera: build with PGXS
#   make && make install && make installcheck
# On Windows with MSVC use build.cmd and test.cmd instead.

EXTENSION = tessera
MODULE_big = tessera
OBJS = src/layout.o src/convert.o src/io.o src/ops.o src/compare.o
DATA = sql/tessera--dev.sql
DOCS = README.md

REGRESS = setup text access convert edit compare storage dead_type
REGRESS_OPTS = --inputdir=test --outputdir=test
EXTRA_CLEAN = test/results test/regression.diffs test/regression.out

PG_CONFIG ?= pg_config
PGXS := $(shell $(PG_CONFIG) --pgxs)
include $(PGXS)
