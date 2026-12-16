FROM docker.io/maptiler/tileserver-gl:v5.7.0

WORKDIR /opt/plane-radar
COPY config.json FIORD-LICENSE.md ./
COPY styles/ ./styles/
COPY sprites/ ./sprites/

CMD ["--config", "config.json", "--bind", "0.0.0.0", "--port", "8080"]
