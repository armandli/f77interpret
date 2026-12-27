C     OPERATORS: arithmetic, relational, logical and character ones,
C     their precedence, and mixed types
      PROGRAM OPERS
      INTEGER I, J
      LOGICAL T, F
      CHARACTER*3 A, B
      DATA I, J /17, 5/, T, F /.TRUE., .FALSE./, A, B /'ABC', 'ABD'/
      PRINT *, 'ARITHMETIC', I + J, I - J, I * J, I / J, I ** 2, -I
      PRINT *, 'DIVISION  ', (-I) / J, MOD(-I, J), 2 ** (-1)
C     ** groups from the right and binds more tightly than unary minus
      PRINT *, 'POWERS    ', 2 ** 3 ** 2, (2 ** 3) ** 2, -2 ** 2
      PRINT *, 'MIXED     ', I / J * 1.0, I * 1.0 / J, 1 + 2D0, 4 ** .5
      PRINT *, 'COMPLEX   ', (1.0, 2.0) * (3.0, -1.0) + 1
      PRINT *, 'RELATIONS ', I .LT. J, I .LE. J, I .EQ. J, I .NE. J,
     &         I .GT. J, I .GE. J
      PRINT *, 'TEXTS     ', A .LT. B, A .EQ. 'ABC  ', A // B // '!'
C     .NOT. comes before .AND., .AND. before .OR., .EQV. is last
      PRINT *, 'LOGIC     ', T .OR. F .AND. F, (T .OR. F) .AND. F,
     &         .NOT. F .AND. T, T .EQV. F, T .NEQV. F
      PRINT *, 'ALL LEVELS', .NOT. I + J * 2 .GT. 3 ** 3 .OR.
     &         A // 'X' .EQ. 'ABCX' .AND. T
      END
