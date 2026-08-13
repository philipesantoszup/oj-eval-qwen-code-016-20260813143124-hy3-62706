CXX ?= g++-13
CXXFLAGS ?= -O2 -std=c++17

code: bpt.cpp
	$(CXX) $(CXXFLAGS) -o code bpt.cpp

clean:
	rm -f code
