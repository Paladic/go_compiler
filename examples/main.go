package main

import "demo/mathops"

func main() {
    a, b := 2, 3
    a, b = b, a
    var op func(int, int) int
    if a > b { op = mathops.Add } else { op = subtract }
    println(op(a, b))
}
