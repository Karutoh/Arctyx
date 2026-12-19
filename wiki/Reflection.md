# Reflection

Classes carry a type id in the first 8 bytes of each object. `IsA` and `TypeOf` read that word.

## IsA

```text
Bool IsA(pointer, ClassName)
```

`IsA` returns `True` when the object's type is the named class or a class derived from it.

```text
Dog *dog = New Dog()
Animal *animal = dog
Bool isAnimal = IsA(animal, Animal)
Bool isDog = IsA(animal, Dog)
Bool isBar = IsA(animal, Bar)
Del dog
```

The first argument must be a pointer local. The second argument is a known class name. An unknown type fails with `IsA: unknown type "..."`. An unknown pointer fails with `IsA: unknown pointer "..."`.

## TypeOf

```text
UInt_64 id = TypeOf(dog)
```

`TypeOf` returns the type id stored in the object. The value matches the class symbol id assigned during compilation.

## Upcast

A derived pointer may initialize a parent pointer:

```text
Dog *dog = New Dog()
Animal *animal = dog
```

The object keeps the derived type id, so `IsA(animal, Dog)` remains `True`.

A store that is not a valid upcast is rejected.

## Requirements

Reflection applies to `Class` objects created by `New` or by stack construction. The constructor writes the type id before user code runs. Structs do not carry this type-id word.
