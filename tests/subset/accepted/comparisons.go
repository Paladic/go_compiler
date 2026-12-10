package main

func compare(a, b int) {
    var n = +a - b/2%b
    if n != b && n <= a || a > b && a >= n {
        switch n {}
    }
    switch a { case 1: b++; }
}
