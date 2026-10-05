CC     = g++
CFLAGS = -Wall -Wextra -std=c++11

all: user

user: user.cpp clientUDP.cpp clientUDP.h clientTCP.cpp clientTCP.h validation.cpp validation.h
	$(CC) $(CFLAGS) -o user user.cpp clientUDP.cpp clientTCP.cpp validation.cpp

clean:
	rm -f user

.PHONY: all clean
