FROM python:3.13-slim
RUN apt-get update && apt-get install -y --no-install-recommends ffmpeg && rm -rf /var/lib/apt/lists/*
WORKDIR /app
COPY requirements*.txt ./
ARG REQUISITOS=requirements-local.txt
RUN pip install --no-cache-dir -r ${REQUISITOS}
COPY vd_servidor ./vd_servidor
RUN useradd --uid 10001 --create-home dictado && mkdir /datos && chown dictado /datos
USER dictado
# Los modelos se guardan en /datos/modelos para no bajarlos de nuevo al actualizar
ENV HF_HOME=/datos/modelos PYTHONUNBUFFERED=1
VOLUME /datos
EXPOSE 7411
HEALTHCHECK --interval=30s --timeout=5s --start-period=60s --retries=3 \
  CMD ["python", "-c", "import urllib.request as u; u.urlopen('http://127.0.0.1:7412/salud', timeout=4)"]
ENTRYPOINT ["python", "-m", "vd_servidor"]
CMD ["servir", "--config", "/datos/config.toml"]
