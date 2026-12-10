# DickBot

A Telegram bot written in C where chat members compete to "grow" the biggest... well, you know. Pure fun, zero seriousness.

## Requirements

- A C compiler (GCC or Clang)
- [CMake](https://cmake.org/) 3.x or newer
- [libcurl](https://curl.se/libcurl/) (development headers)
- A Telegram bot token from [@BotFather](https://t.me/BotFather)

Installing the dependencies on Debian/Ubuntu:

```sh
sudo apt install build-essential cmake libcurl4-openssl-dev
```

## Setup

1. Clone the repository:

   ```sh
   git clone https://github.com/trindadedev13/dickbot
   cd dickbot
   ```

2. Create your configuration file from the example and fill in the values:

   ```sh
   cp .env.example .env
   ```

## Building

```sh
cmake -B build -S .
cmake --build build
```

The binary will be created at `build/dickbot`.

## Running

Load the .env and run the executable:

```sh
set -a
. .env
set +a
./build/dickbot
```

## Contributing

Issues and pull requests are welcome.