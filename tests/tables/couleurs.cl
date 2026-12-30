// un module avec ses tables
table SEUILS: float = [0.0, 0.25, 0.5, 1.0]

def palier(k: int) -> float {
    return SEUILS[k] * 2.0
}
