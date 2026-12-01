собирал в Ubuntu в Docker.

```text
$ uname -sm
Linux aarch64
$ gcc --version | head -1
gcc (Ubuntu 11.4.0-1ubuntu1~22.04.3) 11.4.0
$ g++ --version | head -1
g++ (Ubuntu 11.4.0-1ubuntu1~22.04.3) 11.4.0
$ ld --version | head -1
GNU ld (GNU Binutils for Ubuntu) 2.38
```

### 1. Статическая библиотека

**1. Что делает `ar rcs` и что будет со второго раза?**

```text
$ gcc -c vector_math.c -o vector_math.o
$ ar rcs libmath_static.a vector_math.o
$ ar t libmath_static.a
vector_math.o
$ ar rcs libmath_static.a vector_math.o
$ ar t libmath_static.a
vector_math.o
```

`r` кладёт объектник в архив и заменяет старый с тем же именем. `c` убирает предупреждение при создании нового архива. `s` обновляет индекс символов, по которому линкер ищет нужный объектник. Запустил дважды, внутри так и остался один `vector_math.o`.

**2. Почему у `main` обычное имя?**

```text
$ g++ -c main.cpp -o main.o
$ nm main.o | grep -E ' (main|dot_product|get_lib_version)$'
                 U dot_product
                 U get_lib_version
0000000000000000 T main
$ g++ main.o -L. -lmath_static -o app_static
$ ./app_static
Library version: v2.4.1-release
Dot product result: 32
```

`T main` значит, что `main` определена в этом объектнике. Для `main` у g++ особое правило. Стартовый код программы вызывает её по имени `main`, поэтому компилятор оставляет это имя как есть. У двух функций из `vector_math.h` имена тоже обычные из-за `extern "C"`. Пока у них `U`, определения линкер потом возьмёт из архива.

### 2. Динамическая библиотека

**1. Что получилось без `-fPIC`?**

```text
$ gcc -c vector_math.c -o vector_math_nopic.o
$ gcc -shared -o libmath_broken.so vector_math_nopic.o; echo $?
0
$ gcc -dM -E -x c /dev/null | grep -E '__PIC__|__PIE__'
#define __PIE__ 2
#define __PIC__ 2
$ readelf -rW vector_math_nopic.o | grep R_AARCH64_ | grep data.rel.local
0000000000000000  0000000700000113 R_AARCH64_ADR_PREL_PG_HI21 0000000000000000 .data.rel.local + 0
0000000000000004  0000000700000115 R_AARCH64_ADD_ABS_LO12_NC 0000000000000000 .data.rel.local + 0
$ readelf -h libmath_broken.so | grep 'Type:'
  Type:                              DYN (Shared object file)
```

у меня `libmath_broken.so` собралась. Код возврата `0`, тип файла `DYN`. По выводу gcc видно, что в этой Ubuntu по умолчанию включён PIE. Обе релокации из кода ведут к локальной `LIB_VERSION` в `.data.rel.local`, линкер смог их разрешить. Поэтому на исходнике из условия ошибки не вышло.

**2. Как изменился `text` и куда делся код функций?**

```text
$ gcc -c -fPIC vector_math.c -o vector_math_pic.o
$ gcc -shared -o libmath_dynamic.so vector_math_pic.o
$ g++ main.o -L. -lmath_dynamic -o app_dynamic
$ LD_LIBRARY_PATH=. ./app_dynamic
Library version: v2.4.1-release
Dot product result: 32
$ size app_static app_dynamic
   text	   data	    bss	    dec	    hex	filename
   3286	    760	     16	   4062	    fde	app_static
   3218	    784	     16	   4018	    fb2	app_dynamic
```

в колонке `text` было 3286 байт, стало 3218, разница 68 байт. Посмотрел, где теперь лежат сами функции.

```text
$ nm -A app_static app_dynamic libmath_dynamic.so | grep -E ' (dot_product|get_lib_version)$'
app_static:0000000000000cbc T dot_product
app_static:0000000000000cac T get_lib_version
app_dynamic:                 U dot_product
app_dynamic:                 U get_lib_version
libmath_dynamic.so:00000000000005a4 T dot_product
libmath_dynamic.so:0000000000000594 T get_lib_version
$ readelf -d app_dynamic | grep libmath_dynamic
 0x0000000000000001 (NEEDED)             Shared library: [libmath_dynamic.so]
```

в `app_static` у обеих функций `T` - их код попал в бинарник. В `app_dynamic` у них `U`, а `T` теперь в `libmath_dynamic.so`. В `NEEDED` видна эта же библиотека, её загрузчик подхватит при запуске.

### 3. Порядок компоновки

**Почему с библиотекой перед `main.o` линковка падает?**

```text
$ g++ -L. -lmath_dynamic main.o -o app_wrong_order
/usr/bin/ld: main.o: in function `main':
main.cpp:(.text+0x74): undefined reference to `get_lib_version'
/usr/bin/ld: main.cpp:(.text+0xbc): undefined reference to `dot_product'
collect2: error: ld returned 1 exit status
$ g++ main.o -L. -lmath_dynamic -o app_correct
$ LD_LIBRARY_PATH=. ./app_correct
Library version: v2.4.1-release
Dot product result: 32
$ g++ -### -L. -lmath_dynamic main.o -o app_wrong_order 2>&1 | grep collect2 | grep -o -- '--as-needed' | head -1
--as-needed
```

`U` - символы, для которых ещё ищем определение, `D` - уже найденные определения, `E` - объектники, которые вошли в сборку. Здесь g++ передал линкеру `--as-needed`.

в первой команде линкер встречает `.so`, когда в `U` ещё нет ни `dot_product`, ни `get_lib_version`. Библиотеку он пропускает. Потом в `E` попадает `main.o`, в `D` добавляется `main`, а в `U` появляются обе функции. Линкер уже прошёл `.so`, так что к концу обе ссылки висят.

во второй команде `main.o` попадает в `E` первым. К моменту обработки `.so` обе ссылки уже в `U`, линкер находит их определения и оставляет библиотеку в `NEEDED`. Поэтому программа собирается.

### 4. Name mangling и `extern "C"`

**Какие имена получились без `extern "C"`?**

закомментировал обе части обёртки в `vector_math.h` и пересобрал `main.o`.

```text
$ cp vector_math.h vector_math.h.orig
$ sed -i '/^#ifdef __cplusplus/,/^#endif/s|^|//|' vector_math.h
$ g++ -c main.cpp -o main.o
$ g++ main.o -L. -lmath_dynamic -o app_dynamic
/usr/bin/ld: main.o: in function `main':
main.cpp:(.text+0x74): undefined reference to `get_lib_version()'
/usr/bin/ld: main.cpp:(.text+0xbc): undefined reference to `dot_product(int const*, int const*, int)'
collect2: error: ld returned 1 exit status
```

```text
$ nm main.o | grep dot
                 U _Z11dot_productPKiS0_i
$ nm libmath_dynamic.so | grep dot
00000000000005a4 T dot_product
$ nm main.o | grep get_lib_version
                 U _Z15get_lib_versionv
$ nm libmath_dynamic.so | grep get_lib_version
0000000000000594 T get_lib_version
$ nm -C main.o | grep -E 'dot_product|get_lib_version'
                 U dot_product(int const*, int const*, int)
                 U get_lib_version()
```

теперь `main.o` ищет `_Z11dot_productPKiS0_i` и `_Z15get_lib_versionv`. g++ закодировал в именах типы аргументов, их видно через `nm -C`. В библиотеке, собранной через gcc, остались `dot_product` и `get_lib_version`. Имена разошлись, отсюда и `undefined reference` даже при правильном порядке линковки.

вернул `extern "C"` и проверил ещё раз.

```text
$ mv vector_math.h.orig vector_math.h
$ g++ -c main.cpp -o main.o
$ g++ main.o -L. -lmath_dynamic -o app_dynamic
$ LD_LIBRARY_PATH=. ./app_dynamic
Library version: v2.4.1-release
Dot product result: 32
```
