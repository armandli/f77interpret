C     Array sections as actual arguments (ADR-061): those with gaps are
C     copied, and copied back after the call.
      PROGRAM SECARG
      INTEGER A(10), M(3,4), I, J, K, TOTAL, IV(8), N
      REAL X(2,3), R
      CHARACTER*4 C(5)
      EXTERNAL TOTAL
      DATA C /'abcd', 'efgh', 'ijkl', 'mnop', 'qrst'/
      DO 10 I = 1, 10
        A(I) = I
   10 CONTINUE
      DO 20 J = 1, 4
        DO 20 I = 1, 3
          M(I,J) = 10 * I + J
   20 CONTINUE
      CALL TWICE(A(2:4), 3)
      PRINT *, A
      CALL TWICE(A(1:10:3), 4)
      PRINT *, A
      CALL TWICE(A(10:1:-4), 3)
      PRINT *, A
      CALL TWICE(M(2,:), 4)
      PRINT *, M
      CALL TWICE((M(2,:)), 4)
      CALL TWICE(M(2,:) + 1, 4)
      PRINT *, M
      CALL TWICE(M(3:1:-2,2:4:2), 4)
      PRINT *, M
      CALL TWICE(M(:,2:3), 6)
      PRINT *, M
      CALL TWICE(A(5:4), 0)
      K = TOTAL(M(1,:), 4) + TOTAL(A(::2), TOTAL(A(1:9:8), 2) * 0 + 5)
      PRINT *, K, M(1,:), A
C     passed on, also with gaps
      CALL ONWARD(A(10:1:-1), 10)
      PRINT *, A
      CALL MATRIX(M(1:3:2,:), 2, 4)
      PRINT *, M
C     CHARACTER
      CALL MARK(C(1:5:2), 3)
      PRINT *, C
      CALL MARK(C(2:3)(2:3), 2)
      PRINT *, C
      CALL MARK(C(:1), 1)
      PRINT *, C
C     alternate RETURN, ENTRY, a dummy that is no array
      CALL ALT(A(1:3:2), *30)
      PRINT *, 'not here'
   30 PRINT *, A
      CALL NEGATE(2, A(2:10:8))
      PRINT *, A
      CALL ONE(A(9:3:-3))
      PRINT *, A
C     intrinsic subroutines
      CALL RANDOM_NUMBER(X(1,:))
      PRINT *, ALL(X(1,:) .GE. 0.0 .AND. X(1,:) .LT. 1.0)
      IV = -1
      CALL DATE_AND_TIME(VALUES=IV(8:1:-1))
      PRINT *, IV(8) .GT. 2000, ALL(IV(4:7) .GE. -900)
C     statement order of nested calls
      N = TOTAL(A(1:TOTAL(A(1:3:2), 2)*0+9:4), 3)
      PRINT *, N, A
      R = 0
      END
      SUBROUTINE TWICE(X, N)
      INTEGER N, X(N), I
      DO 10 I = 1, N
        X(I) = X(I) * 2
   10 CONTINUE
      END
C     the sum, adding one to each element
      INTEGER FUNCTION TOTAL(X, N)
      INTEGER N, X(*), I
      TOTAL = 0
      DO 10 I = 1, N
        TOTAL = TOTAL + X(I)
        X(I) = X(I) + 1
   10 CONTINUE
      END
      SUBROUTINE ONWARD(X, N)
      INTEGER N, X(N)
      CALL TWICE(X(1:N:3), (N + 2) / 3)
      CALL TWICE(X(2:3), 2)
      X(N:N) = X(1:1) + X(2:2)
      END
      SUBROUTINE MATRIX(X, M, N)
      INTEGER M, N, X(M,N)
      X(:,1) = X(:,N)
      X(2,2:) = 0
      CALL TWICE(X(1,:), N)
      END
      SUBROUTINE MARK(C, N)
      INTEGER N
      CHARACTER*(*) C(N)
      C(:)(1:1) = '*'
      C(N)(LEN(C):) = '+'
      END
      SUBROUTINE ALT(X, *)
      INTEGER X(2)
      X = X + 100
      RETURN 1
      END
      SUBROUTINE FIRST(N, X)
      INTEGER N, X(N), Y(N)
      X = 0
      RETURN
      ENTRY NEGATE(N, Y)
      Y = -Y
      END
      SUBROUTINE ONE(X)
      INTEGER X
      X = 77
      END
