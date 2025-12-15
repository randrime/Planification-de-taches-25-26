CC = gcc
CFLAGS = -Wall -Wextra -g -O0 -fsanitize=address,undefined -I include

SRC_DAEMON = src/erraid.c src/util.c src/load.c src/exec.c src/communication.c
SRC_CLIENT = src/tadmor.c src/communication.c src/util.c
TARGET_DAEMON = erraid
TARGET_CLIENT = tadmor

all: $(TARGET_DAEMON) $(TARGET_CLIENT)

$(TARGET_DAEMON): $(SRC_DAEMON)
	$(CC) $(CFLAGS) -o $(TARGET_DAEMON) $(SRC_DAEMON)

$(TARGET_CLIENT): $(SRC_CLIENT)
	$(CC) $(CFLAGS) -o $(TARGET_CLIENT) $(SRC_CLIENT)

distclean:
	rm -f $(TARGET_DAEMON) $(TARGET_CLIENT) *.o
