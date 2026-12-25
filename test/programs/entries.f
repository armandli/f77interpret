C     ENTRY in subroutines and functions
      PROGRAM ENTS
      EXTERNAL PUT, TAKE
      REAL A(6), AREA, PERIM, F, G
      DOUBLE PRECISION DG
      INTEGER IG
      CHARACTER*5 W, WLONG*5, NAME
      DATA A /1., 2., 3., 4., 5., 6./
      PRINT *, 'BEFORE ITS UNIT'
      CALL PUT(3)
      CALL ADD(4)
      CALL SHOW
      CALL RESET()
      CALL SHOW
      CALL STORE(10, 20)
      CALL SHOW
      CALL BOTH(PUT)
      CALL SHOW
      PRINT *, AREA(2.0, 3.0), PERIM(3.0, 2.0)
      CALL MAT(A, 2, 3)
      CALL VEC(3, A, 2)
      CALL STAR(1, A(2), 2)
      CALL TEXT('hello')
      CALL TEXT2(3, 'ab')
      PRINT *, F(1.0), IG(1.0), DG(1.0D0)
      PRINT *, W(1), '|', WLONG(2), '|', NAME(3), '|'
      CALL ONLY(5)
      CALL WORK(3)
      CALL WORK5(2)
      CALL TAKE(1, 2, 3)
      CALL TAKE2(3, 1)
      END

      SUBROUTINE STORE(I, J)
      SAVE
      INTEGER TOTAL
      DATA TOTAL /0/, N /0/
      TOTAL = I + J
      RETURN
      ENTRY PUT(J)
      TOTAL = J
      N = N + 1
      RETURN
      ENTRY ADD(I)
      TOTAL = TOTAL + I
      N = N + 1
      RETURN
      ENTRY RESET
      TOTAL = 0
      RETURN
      ENTRY SHOW()
      PRINT *, 'TOTAL', TOTAL, N
      END

      SUBROUTINE BOTH(S)
      EXTERNAL S
      CALL S(99)
      END

      REAL FUNCTION AREA(X, Y)
      AREA = X * Y
      RETURN
      ENTRY PERIM(Y, X)
      PERIM = 2 * X + 2 * Y
      IF (X .EQ. 2.0) AREA = AREA + 0.5
      END

C     bounds and lengths from the list of the ENTRY
      SUBROUTINE MAT(A, M, N)
      REAL A(M, N), V(M * 3), B(*)
      DO 10 I = 1, M
   10 PRINT *, (A(I, J), J = 1, N)
      RETURN
      ENTRY VEC(N, A, M)
      V(3 * M) = 1.0
      PRINT *, M, V(3 * M), A(2, 3), A(M, 1)
      RETURN
      ENTRY STAR(N, B, M)
      PRINT *, B(1), B(5), M, N
      END

      SUBROUTINE TEXT(C)
      CHARACTER*(*) C
      CHARACTER*(LEN(C) + 1) L
      GO TO 5
      ENTRY TEXT2(N, C)
      PRINT *, N
    5 L = C // '!'
      PRINT *, LEN(C), LEN(L), L
      END

C     results of several types are one variable
      REAL FUNCTION F(X)
      INTEGER IG
      DOUBLE PRECISION DG, D
      F = X + 1
      RETURN
      ENTRY IG(X)
      F = X
      RETURN
      ENTRY DG(D)
      DG = D / 3
      END

      CHARACTER*5 FUNCTION W(I)
      CHARACTER*5 WLONG
      CHARACTER*(*) NAME
      W = 'short'
      RETURN
      ENTRY WLONG(I)
      WLONG = 'a longer one'
      RETURN
      ENTRY NAME(I)
      NAME = 'name'
      IF (LEN(NAME) .EQ. 5) NAME(5:5) = CHAR(ICHAR('0') + I)
      END

C     reached only through its ENTRY; another one is fallen through
      SUBROUTINE NEVER
      PRINT *, 'NEVER'
      ENTRY ONLY(K)
      PRINT *, 'ONLY', K
      ENTRY FALL(K)
      PRINT *, 'FALL', K
      END

      SUBROUTINE WORK(N)
      INTEGER A(N), LAST
      SAVE LAST
      DO 10 I = 1, N
   10 A(I) = I * I
      LAST = A(N)
      PRINT *, A
      RETURN
      ENTRY WORK5(N)
      PRINT *, 'LAST', LAST
      END

      SUBROUTINE TAKE(I, J, K)
      PRINT *, I, J, K
      RETURN
      ENTRY TAKE2(K, I)
      PRINT *, K, I
      END
