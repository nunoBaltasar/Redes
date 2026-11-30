CXX      = g++
CXXFLAGS = -Wall -Wextra -std=c++11 -pthread -Iinclude
LDFLAGS  = -pthread

# make VERBOSE=1 -> mostra as mensagens trocadas com o DS (só para desenvolvimento;
# o make normal, usado na entrega, compila sem isto)
ifeq ($(VERBOSE),1)
CXXFLAGS += -DVERBOSE
endif

# Todos os .cpp de src/ e das suas subpastas; os .o ficam em build/ com a mesma estrutura
SRCS = $(wildcard src/*.cpp src/*/*.cpp)
OBJS = $(patsubst src/%.cpp,build/%.o,$(SRCS))
DEPS = $(OBJS:.o=.d)

all: user

# Um só executável, na pasta atual (exigido pelo enunciado)
user: $(OBJS)
	$(CXX) $(LDFLAGS) -o $@ $^

# -MMD -MP gera um .d por ficheiro com os headers de que ele depende:
# alterar um .hpp recompila só os .cpp que o incluem
build/%.o: src/%.cpp .flags
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -MMD -MP -c $< -o $@

# Guarda as flags da última compilação. Só muda (e força a recompilação)
# quando as flags mudam, ex.: passar de make para make VERBOSE=1
.flags: FORCE
	@echo '$(CXXFLAGS)' | cmp -s - $@ || echo '$(CXXFLAGS)' > $@

clean:
	rm -rf build user .flags

FORCE:

.PHONY: all clean FORCE

-include $(DEPS)
