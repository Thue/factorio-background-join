background_join.so: background_join.c
	gcc -shared -fPIC -O2 -g -Wall -Wextra -o $@ $< -lpthread
clean:
	rm -f background_join.so
