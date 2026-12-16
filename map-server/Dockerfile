FROM docker.io/maptiler/tileserver-gl:v5.7.0@sha256:24d0364e1d40da0ae3fb3269f617c26e36a883ad4b7454e5c4064a8795bfc807

WORKDIR /opt/plane-radar
COPY config.json FIORD-LICENSE.md ./
COPY styles/ ./styles/
COPY sprites/ ./sprites/

CMD ["--config", "config.json", "--bind", "0.0.0.0", "--port", "8080"]
