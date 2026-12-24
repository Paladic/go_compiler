package p
func f(x int){
    ;;; x++;; x--;;;
    {;;;}
    switch x { case 0: ;;; case 1: x++;; fallthrough;; default: ;; x--;; }
}
