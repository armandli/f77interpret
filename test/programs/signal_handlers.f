C     Procedures as handlers of signals that the program sends to itself.
      EXTERNAL H, H2, HF, HF2
      INTEGER HF, P, GETPID
      COMMON /C/ K, L
      P = GETPID()
      CALL SIGNAL(30, H, J)
      PRINT *, J, K
      CALL KILL(P, 30)
      PRINT *, 'ONE', K
      PRINT *, 'BEFORE', LAST(H2) .NE. 0
      CALL KILL(P, 30)
      PRINT *, 'TWO', K
      CALL SIGNAL(30, 1, J)
      CALL KILL(P, 30)
      CALL SIGNAL(30, 0, J)
      PRINT *, 'IGNORED', K, J
C     a dummy procedure, a function, one that signals itself
      CALL SET(H)
      CALL KILL(P, 31)
      PRINT *, 'DUMMY', K
      CALL SIGNAL(31, HF)
      CALL KILL(P, 31)
      PRINT *, 'FUNCTION', K, L
C     within a function reference, at its end and in loops
      CALL SIGNAL(30, H)
      X = F(P) + 1
      PRINT *, X, K
      DO 10 I = 1, 3
10    CALL KILL(P, 30)
      PRINT *, 'LOOP', K
      K = 0
      CALL KILL(P, 30)
20    IF (K .EQ. 0) GO TO 20
      DO WHILE (K .LT. 1)
      END DO
C     an alarm that never comes
      CALL ALARM(1000, H, J)
      CALL ALARM(0, H, J)
      PRINT *, 'LEFT', J .GT. 990, J .LE. 1000
      CALL ALARM(-1, H, J)
      PRINT *, 'NEGATIVE', J
      CALL SIGNAL(999, H, J)
      PRINT *, 'INVALID', J
C     output within a handler, which ends the program
      CALL SIGNAL(30, HF2)
      CALL KILL(P, 30)
      PRINT *, 'NOT REACHED'
      END

      INTEGER FUNCTION LAST(Q)
      EXTERNAL Q
      LAST = SIGNAL(30, Q)
      END

      SUBROUTINE SET(Q)
      EXTERNAL Q
      CALL SIGNAL(31, Q)
      END

      SUBROUTINE H
      COMMON /C/ K, L
      K = K + 1
      CALL SIGNAL(30, H)
      END

      SUBROUTINE H2
      COMMON /C/ K, L
      K = K + 10
      END

      INTEGER FUNCTION HF()
      COMMON /C/ K, L
      INTEGER GETPID
      L = L + 1
      IF (L .LT. 3) CALL KILL(GETPID(), 31)
      HF = 0
      END

      REAL FUNCTION F(P)
      INTEGER P
      F = 2
      CALL KILL(P, 30)
      END

      SUBROUTINE HF2
      WRITE (*, '(A)') 'IN THE HANDLER'
      STOP
      END
