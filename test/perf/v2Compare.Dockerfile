#
# v2Compare.Dockerfile - the coraine image with the NGSIv2 API plugin (ngsiv2.so), for test/perf/v2Compare.sh
#
# Copyright 2026 Seamware
# SPDX-License-Identifier: Apache-2.0
#
# The plugin is compiled in the release image's builder stage - the same vendored libs and flags as the broker it
# is loaded into - and added to the release image. The build context is the corNgsiV2 clone:
#
#   make docker DOCKER_TAG=coraine:perf
#   docker build -f docker/Dockerfile --target builder --build-arg BUILD=release -t coraine:perf-builder .
#   docker build -f test/perf/v2Compare.Dockerfile -t coraine:perf-v2 ../corNgsiV2
#
ARG BASE=coraine:perf
ARG BUILDER=coraine:perf-builder

FROM ${BUILDER} AS v2
COPY . /root/git/corNgsiV2
RUN make -C /root/git/corNgsiV2 clean && make -C /root/git/corNgsiV2 BUILD=release

FROM ${BASE}
COPY --from=v2 /root/git/corNgsiV2/ngsiv2.so /opt/seamware/plugins/api/ngsiv2.so
