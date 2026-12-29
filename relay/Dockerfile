FROM python:3.13-alpine
RUN adduser -D -u 10001 relay && mkdir /data && chown relay /data
COPY relay.py website.py extras.py page.html /
COPY sources /sources
USER relay
VOLUME /data
EXPOSE 3139/tcp 3139/udp
HEALTHCHECK --interval=60s --timeout=5s CMD wget -qO /dev/null http://127.0.0.1:3139/v1/status
CMD ["python", "-u", "/relay.py"]
