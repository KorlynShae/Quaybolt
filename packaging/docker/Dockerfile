ARG BASE=ubuntu:24.04
FROM ${BASE} AS base
ARG MIRROR
COPY setup.sh /opt/setup.sh
RUN bash /opt/setup.sh sources

FROM base AS builder
RUN bash /opt/setup.sh build
COPY fonts.sh /opt/fonts.sh
RUN bash /opt/fonts.sh

FROM base AS tester
RUN bash /opt/setup.sh test
COPY fonts.sh /opt/fonts.sh
RUN bash /opt/fonts.sh
