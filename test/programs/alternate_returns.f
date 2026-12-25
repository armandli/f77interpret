C     alternate returns
      PROGRAM ALTRET
      EXTERNAL PICK
      DO 50 I = -1, 4
      CALL PICK(I, *10, *20, *30)
      PRINT *, I, ' PLAIN'
      GO TO 50
   10 PRINT *, I, ' TEN'
      GO TO 50
   20 PRINT *, I, ' TWENTY'
      GO TO 50
   30 PRINT *, I, ' THIRTY'
   50 CONTINUE
C     stars among the arguments, the same label twice
      K = 0
   60 CALL MIX(*60, K, *70, 'text', *70)
      PRINT *, 'MIX', K
   70 PRINT *, 'SEVENTY', K
      IF (K .LT. 6) GO TO 60
C     out of nested blocks and loops
      DO 90 I = 1, 3
        DO 80 J = 1, 3
          IF (I .NE. J) THEN
            CALL ESCAPE(I * J, *90, *100)
            PRINT *, 'STAYS', I, J
          END IF
   80   CONTINUE
        PRINT *, 'NEVER HERE FOR 2', I
   90 CONTINUE
      PRINT *, 'NOT REACHED'
  100 PRINT *, 'OUT AT', I, J
C     the last statement of a loop
      DO 110 I = 1, 3
  110 CALL ESCAPE(I + 3, *120, *120)
      PRINT *, 'WHOLE LOOP', I
  120 PRINT *, 'LOOP LEFT AT', I
C     ENTRYs, a dummy procedure, a logical IF, more labels than stars
      CALL LATE(*130, 2, *140)
  130 PRINT *, 'WRONG'
  140 CONTINUE
      CALL PASS(PICK)
      IF (I .GT. 0) CALL PICK(2, *150, *160)
  150 PRINT *, 'WRONG'
  160 PRINT *, 'DONE'
      END

      SUBROUTINE PICK(N, *, *, *)
      INTEGER*8 L
      L = N
      RETURN L
      END

      SUBROUTINE MIX(*, N, *, TEXT, *)
      CHARACTER*(*) TEXT
      N = N + 1
      IF (N .EQ. 1) RETURN 1
      IF (N .EQ. 2) RETURN LEN(TEXT) - 2
      IF (N .EQ. 3) RETURN 3
      IF (N .EQ. 4) RETURN 4
      IF (N .EQ. 5) RETURN
      END

      SUBROUTINE ESCAPE(N, *, *)
      IF (N .EQ. 2) RETURN 1
      IF (N .EQ. 6) RETURN 2
      RETURN
      ENTRY LATE(*, N, *)
      PRINT *, 'LATE', N
      RETURN N
      END

      SUBROUTINE PASS(S)
      EXTERNAL S
      CALL S(3, *10, *20, *30)
   10 CONTINUE
   20 PRINT *, 'WRONG'
   30 PRINT *, 'PASSED'
      END
