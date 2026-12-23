<div align="center">

# Plataforma de Telecomunicaciones a la Medida

Chat y envío de imágenes por radio LoRa para una zona remota sin Internet,
con servidores Linux y base de datos MariaDB.

<p>
  <img src="https://img.shields.io/badge/lenguaje-C-A8B9CC?logo=c&amp;logoColor=white" alt="C">
  <img src="https://img.shields.io/badge/plataforma-Linux-FCC624?logo=linux&amp;logoColor=black" alt="Linux">
  <img src="https://img.shields.io/badge/base%20de%20datos-MariaDB-003545?logo=mariadb&amp;logoColor=white" alt="MariaDB">
  <img src="https://img.shields.io/badge/comunicaci%C3%B3n-LoRa%20%2F%20UART-7B2CBF" alt="LoRa y UART">
  <img src="https://img.shields.io/badge/licencia-MIT-2EA44F" alt="Licencia MIT">
</p>

<p>
  <img src="Imagenes/portada.svg" alt="Un celular y una Raspberry Pi sin Internet intercambian texto e imágenes por LoRa a 490 MHz con un equipo Ubuntu, que se conecta al servidor en AWS EC2, a su base de datos MariaDB y a los clientes B y C" width="900">
</p>

</div>

## Descripción
Este proyecto consiste en el desarrollo de una solución de telecomunicaciones para una zona remota sin acceso a Internet. Se implementa un sistema de chat y transmisión de imágenes a través de transceptores, utilizando servidores Linux y una base de datos MariaDB.

## Tecnologías Utilizadas
- Lenguaje: C
- Servidores: Linux
- Base de Datos: MariaDB
- Comunicación: Protocolo UART mediante LoRA

## Arquitectura general
![Arquitectura general del sistema](Imagenes/sistema_general.png)

## Implementación
Montaje de prueba: una Raspberry Pi y una laptop, cada una conectada por UART a su propio módulo LoRa RYLR498.

![Raspberry Pi y laptop conectadas a los módulos LoRa sobre una protoboard](Imagenes/implementacion_montaje.jpg)

Transferencia en curso al 87 %: a la izquierda el emisor (`TX`) y a la derecha la Raspberry Pi (`RX`), que recibe paquetes de 100 bytes y valida el CRC de cada uno.

![Terminales del emisor y del receptor durante la transferencia por LoRa](Imagenes/implementacion_transmision.jpg)

## Instalación de dependencias
Ejecuta el instalador interactivo (requiere `bash`):
- Debian/Ubuntu: `bash scripts/install_deps.sh`
- macOS: `bash scripts/install_deps.sh`
- Windows: usa Git Bash/MSYS2/Cygwin o WSL y ejecuta `bash scripts/install_deps.sh`
- Android (Termux): `bash scripts/install_deps.sh`
- Alpine/iSH: `apk add bash` y luego `bash scripts/install_deps.sh`

Si el script no detecta tu entorno, instala manualmente:
- Compilación: `gcc`/`clang`, `make`, `pkg-config`
- MariaDB Connector/C (`mysql_config` en el PATH)

## Configuración
Hay una plantilla de variables en `.env.example`.
Pasos sugeridos:
1. `cp .env.example .env`
2. Ajusta `DB_HOST`, `DB_USER`, `DB_PASS`, `DB_NAME`, `DB_PORT`
3. Ajusta `SERVER_IP` y `SERVER_PORT` si el cliente no está en localhost

Alternativa interactiva:
- `./scripts/run_env.sh` pregunta si eres server o cliente, genera `.env` y ejecuta el binario correspondiente.

## Compilación
Desde la carpeta `source/`:
```
make
```
Esto genera los binarios `server`, `cliente`, `pi`, `ubuntu` y `cel`.

## Manual de uso
Servidor y cliente (TCP):
1. Inicia el servidor: `./server`
2. En otra terminal, inicia el cliente: `./cliente`

Comandos disponibles en el cliente:
- `1` / `2`: login o registro
- `/who`: ver clientes conectados
- `/saldo`: consultar saldo
- `/buy <monto>`: recargar saldo (ej: `/buy 10`)
- `/dest <A|B|C>`: cambiar destino de mensajes
- `send_tiff <dest> <archivo>`: enviar imagen TIFF (ej: `send_tiff B 2.tiff`)
- `/exit`: salir

Utilidades LoRa:
- Raspberry (servidor LoRa): `./pi [dispositivo]`
- Ubuntu (cliente LoRa): `./ubuntu [dispositivo]`
- Celular/Termux: `./cel`
Si no se indica dispositivo, se usa `/dev/ttyUSB1`.

## Licencia
MIT. Ver `LICENSE`.

## Autores
- Maickol A. Fernández Obando
- Yerbis Vargas Morales
