# Tutorial

You have a calculation. You want to explain it, run it, and get the same answer in more than one language. With
Algodown you write the explanation, the steps and the expected answer in one Markdown file, called a **spec**. Its name
normally ends in `.md`. The **compiler** checks it. A **pack** writes source code in the language you
choose, the **target**.

## Get ready

You need a terminal, a text editor and a C11 compiler available as `cc`. The first example also uses Python 3 and
Node.js. On Windows, use the [Windows guide](../algodown/README.md#windows) for the build commands. If you installed a
[release](install.md), skip the two `build.sh` commands and use its `algodown` in place of `algodown/build/algodown`.

Run every command from the repository root, the folder that holds `docs/` and `algodown/`. Nothing is installed on your
system: everything goes in `algodown/build/`.

## Count even numbers in C, Python and JavaScript

How many even numbers are there from 1 through 6? Open [the spec](examples/15_count_even.md) and read its steps. The
loop visits 1 through 6 and counts each number whose remainder is zero when divided by two. Then run it on three
targets.

```sh
sh algodown/build.sh compiler algodown/build
sh algodown/build.sh generators algodown/build/packs c python javascript
for target in c python javascript; do
    algodown/build/algodown run docs/examples/15_count_even.md --target "$target" \
        -o "algodown/build/count-even/$target"
done
```

Look for three lines of output, one per target.

```text
Even numbers: 3
Even numbers: 3
Even numbers: 3
```

The three numbers are 2, 4 and 6. Look at the generated files in `algodown/build/count-even/`. In the C program, find
the comment ending in `15_count_even.md:35`. It names the step in the spec that the line came from.

## 1. A first program

Save this as `hello.md` in the repository root, as plain UTF-8 text. The lines between `---` name the project, and
`## Main` holds the steps that run. A step ends with a period.

````algodown
---
project: hello
---

# Hello

This prose is documentation. The `## Main` section below is the program.

## Main

1. Let *name* be "Algodown".
2. Print "Hello, {*name*}!".
3. Print ⌊7 / 2⌋, 7 / 2, 2 ^ 10, round(2.5).
````

```output
Hello, Algodown!
3 3.5 1024 2
```

Check the spec, generate C, then compile and run it.

```sh
sh algodown/build.sh compiler algodown/build
algodown/build/algodown check hello.md
sh algodown/build.sh generators algodown/build/packs c
algodown/build/algodown build hello.md --target c -o algodown/build/tutorial
cc -std=c11 algodown/build/tutorial/hello.c algodown/build/tutorial/mdc.c -lm -o algodown/build/tutorial/hello
algodown/build/tutorial/hello
```

`⌊7 / 2⌋` gives `3`, `/` alone gives `3.5`, and `round(2.5)` rounds to the even number `2`.

You can write the same Main section as fenced code. It prints the same output.

````markdown
## Main

```algodown
name = "Algodown"
print(f"Hello, {name}!")
print(7 // 2, 7 / 2, 2 ** 10, round(2.5))
```
````

### Check the answer

Add the answer you expect to the end of `hello.md`:

````markdown
## Output

```text
Hello, Algodown!
3 3.5 1024 2
```
````

Then compare the program with it. Build more packs and name more targets to compare them all.

```sh
algodown/build/algodown test hello.md --target c -o algodown/build/hello-test
```

Now change only the greeting in step 1 and test again. The spec is still valid, but the test fails, because the
answer no longer matches. Decide which one you meant and make the two agree.

### Fix a mistake

Change `*name*` in step 2 to `*nme*` and run `algodown/build/algodown check hello.md`. The error names the line and the
column and suggests the spelling. The [diagnostic gallery](diagnostics.md) shows ten common mistakes with their
corrections.

## 2. Classes, records and interfaces

Types have their own sections. A table declares a class's fields and rules,
and a subheading introduces each method. Save this as `zoo.md` in the
repository root.

````algodown
---
project: zoo
---

# A small zoo

## Interface: Speaker

### speak

Gives text.

## Abstract class: Animal implements Speaker

| field | type | rule     |
|-------|------|----------|
| name  | text | required |
| legs  | whole number | 0..8 |

### sound

It is abstract.

Gives text.

### speak

Gives text.

1. Return "{the *name* of *self*} says {*self*.sound()}".

## Class: Dog extends Animal

### sound

Gives text.

1. Return "woof".

## Class: Bird extends Animal

| field | type | default |
|-------|------|---------|
| flies | true or false | True |

### sound

Gives text.

1. Return "tweet".

### speak

Gives text.

1. Let *extra* be "" if the *flies* of *self*, otherwise " (on foot)".
2. Return `super().speak()` + *extra*.

## Record: Visit

A visit is a value: two visits with the same fields are equal.

| field  | type |
|--------|------|
| animal | text |
| minutes | whole number |

## Main

1. Let *animals*, list of Animal, be [Dog("Rex", 4), Bird("Tweety", 2), Bird("Pingu", 2, false)].
2. For each *animal* in *animals*:
   1. Print *animal*.speak().
3. Let *total legs* be 0.
4. For each *animal* in *animals*:
   1. Increase *total legs* by the *legs* of *animal*.
5. Print "legs:", *total legs*.
6. Print Visit("Rex", 10) = Visit("Rex", 10), Visit("Rex", 10).
7. Try:
   1. Let *spider* be Dog("Charlotte", 9).
8. If that fails with error *e*:
   1. Print "refused:", the *message* of *e*.
````

```output
Rex says woof
Tweety says tweet
Pingu says tweet (on foot)
legs: 8
True Visit(animal='Rex', minutes=10)
refused: Animal: legs must be <= 8
```

- `Dog("Rex", 4)` takes the fields in table order, with inherited fields first and fields with defaults
  last. The constructor checks the `0..8` rule. The final step handles the error from a dog with nine legs.
- The list holds dogs and birds. Each animal's `speak` method runs according to its class.
- The record `Visit` compares by value and prints its fields.

Check and run the example with the compiler and C pack from the quick start.

```sh
algodown/build/algodown check zoo.md
algodown/build/algodown run zoo.md --target c -o algodown/build/zoo
```

## If you get stuck

| What you see | Check first |
|---|---|
| The shell can't find `algodown/build/algodown` | Your folder, and the first error of the compiler build |
| A generator is not installed | `algodown/build/algodown targets`, then build the missing pack |
| The program won't run | The target's own tools. A pack writes source; the target's tools run it |

## Next

- Read the [language](language.md) page, and more [examples](examples/README.md) with written answers.
- Choose among the [targets](targets.md).
- [Port existing Python code](../algodown/README.md#port-existing-code).
- See [what Algodown runs on your computer](security-model.md) before you run someone else's spec.

## Check an experiment

Follow the [0.2 walkthrough](algodown-0.2.md#a-first-experiment) to define a function with units, test it with a table and an expected
error, and run the same tests in C, Python and JavaScript.
