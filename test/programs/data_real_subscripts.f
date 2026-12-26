C     REAL subscripts in DATA that depend on the variable of an implied DO
C     are truncated.
      INTEGER A(9), B(3, 3), C(9), D(9), E(9), F(6)
      DATA (A(I * 1.0), I = 1, 3) /1, 2, 3/
      DATA (A(I + 0.6), I = 4, 6) /4, 5, 6/
      DATA (C(4 - I * 1.0), I = 1, 3) /1, 2, 3/
      DATA (D(2.5 * I / 2), I = 1, 7, 2) /1, 3, 5, 7/
      DATA ((B(I * 1.0, J + 0.9D0), I = 1, 3), J = 1, 2) /6 * 8/
      DATA (E(SQRT(REAL(I))), I = 1, 81, 40) /1, 2, 3/
      DATA (F(SIZE(B(1:I, :), 1)), I = 1, 3) /4, 5, 6/
      PRINT *, A
      PRINT *, B
      PRINT *, C
      PRINT *, D
      PRINT *, E
      PRINT *, F
      END
