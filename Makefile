.PHONY: all clean test
all:
	cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
	cmake --build build -j2
clean:
	rm -rf build data mydb
test: all
	bash tests/run_all.sh
