C     PROCEDURES: statement functions, functions, subroutines, ENTRY,
C     alternate returns, SAVE, procedures as arguments
      PROGRAM PROCS
      REAL AREA, R, INTEGR, SQUARE, CUBE, X, Y, HYPOT2
      INTEGER I, NCALLS
      EXTERNAL SQUARE, CUBE
      INTRINSIC SIN, SQRT
C     statement functions, the second one uses the first
      AREA(R) = 3.14159 * R ** 2
      HYPOT2(X, Y) = SQRT(X * X + Y * Y)
      PRINT *, 'STATEMENT FUNCTIONS', AREA(2.0), HYPOT2(3.0, 4.0)
C     arguments are passed by reference, (X) passes a copy
      X = 1.0
      Y = 2.0
      CALL SWAP(X, Y)
      PRINT *, 'SWAPPED  ', X, Y
      CALL SWAP((X), Y)
      PRINT *, 'COPY     ', X, Y
C     functions of the user and intrinsic ones as arguments
      PRINT 10, 'SQUARE', INTEGR(SQUARE, 0.0, 3.0, 100)
      PRINT 10, 'CUBE', INTEGR(CUBE, 0.0, 2.0, 100)
      PRINT 10, 'SIN', INTEGR(SIN, 0.0, 3.141593, 100)
10    FORMAT (1X, 'INTEGRAL OF ', A6, F10.4)
C     entries share the variables that SAVE keeps
      CALL SETCNT(10)
      DO 20 I = 1, 3
20      CALL COUNT
      PRINT *, 'COUNTER  ', NCALLS()
C     alternate returns: the callee chooses where to go on
      DO 60 I = -1, 1
        CALL SIGNOF(I, *30, *40)
        PRINT *, I, ' NORMAL RETURN'
        GO TO 60
30      PRINT *, I, ' FIRST ALTERNATE'
        GO TO 60
40      PRINT *, I, ' SECOND ALTERNATE'
60    CONTINUE
      END
      SUBROUTINE SWAP(A, B)
      REAL A, B, T
      T = A
      A = B
      B = T
      END
      REAL FUNCTION SQUARE(X)
      SQUARE = X * X
      RETURN
C     an ENTRY of a function has a result of its own
      ENTRY CUBE(X)
      CUBE = X * X * X
      END
C     Simpson's rule with N intervals
      REAL FUNCTION INTEGR(F, A, B, N)
      REAL F, A, B, H, TOTAL
      INTEGER N, I
      EXTERNAL F
      H = (B - A) / N
      TOTAL = F(A) + F(B)
      DO 10 I = 1, N - 1
10      TOTAL = TOTAL + (2 + 2 * MOD(I, 2)) * F(A + I * H)
      INTEGR = TOTAL * H / 3
      END
      SUBROUTINE COUNT
      INTEGER TOTAL, START
      COMMON /CNT/ TOTAL
      SAVE /CNT/
      TOTAL = TOTAL + 1
      RETURN
      ENTRY SETCNT(START)
      TOTAL = START
      END
      INTEGER FUNCTION NCALLS()
      INTEGER TOTAL
      COMMON /CNT/ TOTAL
      SAVE /CNT/
      NCALLS = TOTAL
      END
      SUBROUTINE SIGNOF(I, *, *)
      INTEGER I
      IF (I .LT. 0) RETURN 1
      IF (I .GT. 0) RETURN 2
      END
