FROM python:3.12-slim
WORKDIR /app
COPY nintendoesnt_server.py .
EXPOSE 44777/udp 44778/tcp
CMD ["python", "-u", "nintendoesnt_server.py", "--host", "0.0.0.0", "--udp-port", "44777", "--http-port", "44778"]
